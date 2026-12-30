#include "HTTPFetchBridge.h"
#include "SerialQueueSources.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <netdb.h>
#include <string>
#include <sys/socket.h>
#include <vector>

#import <Foundation/Foundation.h>

namespace {

struct QuantapHTTPFetchWaitSlot {
    dispatch_semaphore_t sem = nullptr;
    std::mutex lock;
    bool abandoned = false;
    QuantapHTTPFetchResult result{};
};

void fetchWaitCallback(
    int32_t status, const uint8_t* body, int32_t len, int32_t error, const char*, void* ctx) {
    auto* holder = static_cast<std::shared_ptr<QuantapHTTPFetchWaitSlot>*>(ctx);
    if (holder == nullptr) return;
    std::shared_ptr<QuantapHTTPFetchWaitSlot> slot = std::move(*holder);
    delete holder;
    if (!slot) return;
    QuantapHTTPFetchResult res{};
    res.status = status;
    res.error = error;
    if (len > 0 && body != nullptr) {
        res.body = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(len)));
        if (res.body != nullptr) {
            std::memcpy(res.body, body, static_cast<size_t>(len));
            res.bodyLen = len;
        } else {
            res.error = ENOMEM;
            res.bodyLen = 0;
        }
    }
    bool signal = false;
    {
        std::lock_guard<std::mutex> guard(slot->lock);
        if (slot->abandoned) {
            std::free(res.body);
            res.body = nullptr;
            res.bodyLen = 0;
        } else {
            slot->result = res;
            signal = true;
        }
    }
    if (signal) dispatch_semaphore_signal(slot->sem);
}

} // namespace

extern "C" void quantap_http_fetch_wait(
    int32_t is_post,
    const char* url,
    const char* headers,
    const uint8_t* body,
    int32_t body_len,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    QuantapHTTPFetchResult* out) {
    if (out == nullptr) return;
    *out = QuantapHTTPFetchResult{};
    if (url == nullptr) {
        out->error = EINVAL;
        return;
    }
    static quantap::support::OwnedSerialQueue doneQueue("quantap.http.fetch.wait");
    dispatch_queue_t done = doneQueue.get();
    auto slot = std::make_shared<QuantapHTTPFetchWaitSlot>();
    slot->sem = dispatch_semaphore_create(0);
    auto holder = std::make_unique<std::shared_ptr<QuantapHTTPFetchWaitSlot>>(slot);
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks) — fetchWaitCallback deletes holder
    const int64_t taskID = quantap_http_fetch_start(
        is_post, url, headers, body, body_len, timeout_seconds, max_bytes, no_redirect, done, fetchWaitCallback, holder.release());
    const double baseTimeout = (std::isfinite(timeout_seconds) && timeout_seconds > 0.0) ? timeout_seconds : 30.0;
    const double waitSeconds = std::clamp(baseTimeout + 10.0, 1.0, 120.0);
    const dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(waitSeconds * 1e9));
    if (dispatch_semaphore_wait(slot->sem, deadline) != 0) {
        QuantapHTTPFetchResult stale{};
        {
            std::lock_guard<std::mutex> guard(slot->lock);
            slot->abandoned = true;
            stale = slot->result;
            slot->result = QuantapHTTPFetchResult{};
        }
        std::free(stale.body);
        quantap_http_fetch_cancel(taskID);
        out->error = ETIMEDOUT;
        return;
    }
    std::lock_guard<std::mutex> guard(slot->lock);
    *out = slot->result;
}

namespace {

dispatch_queue_t redirectCheckQueue();
int hostsDifferURLs(NSURL* from, NSURL* to);
int redirectTargetAllowedForURLs(NSURL* fromURL, NSURL* toURL, int* cachedToPrivate);

struct FetchCallbackJob {
    QuantapHTTPFetchCallback cb = nullptr;
    void* ctx = nullptr;
    int32_t status = 0;
    int32_t error = 0;
    std::string retryAfter;
    std::vector<uint8_t> body;
};

void runFetchCallbackJob(FetchCallbackJob* job) {
    if (job == nullptr || job->cb == nullptr) return;
    const uint8_t* bytes = job->body.empty() ? nullptr : job->body.data();
    const char* retryAfter = job->retryAfter.empty() ? nullptr : job->retryAfter.c_str();
    job->cb(job->status, bytes, static_cast<int32_t>(job->body.size()), job->error, retryAfter, job->ctx);
}

void enqueueFetchCallback(
    dispatch_queue_t queue,
    QuantapHTTPFetchCallback cb,
    void* ctx,
    int32_t status,
    int32_t error,
    NSString* retryAfter,
    NSData* body) {
    if (cb == nullptr || queue == nullptr) return;
    auto job = std::make_unique<FetchCallbackJob>();
    job->cb = cb;
    job->ctx = ctx;
    job->status = status;
    job->error = error;
    if (retryAfter != nil && retryAfter.length > 0) {
        const char* raw = retryAfter.UTF8String;
        if (raw != nullptr) {
            job->retryAfter.assign(raw);
        }
    }
    if (body != nil && body.length > 0) {
        const auto* raw = static_cast<const uint8_t*>(body.bytes);
        job->body.assign(raw, raw + body.length);
    }
    quantap::support::dispatchAsyncOwned<FetchCallbackJob, runFetchCallbackJob>(queue, std::move(job));
}

} // namespace

@interface QuantapHTTPFetchState : NSObject
@property(nonatomic) dispatch_queue_t queue;
@property(nonatomic) QuantapHTTPFetchCallback cb;
@property(nonatomic) void* ctx;
@property(nonatomic) int32_t maxBytes;
@property(nonatomic) int32_t noRedirect;
@property(nonatomic) NSMutableData* body;
@property(nonatomic) NSURLSessionDataTask* task;
@end

@implementation QuantapHTTPFetchState
@end

@interface QuantapHTTPFetchSessionDelegate : NSObject <NSURLSessionDataDelegate>
@property(nonatomic) NSMutableDictionary<NSNumber*, QuantapHTTPFetchState*>* active;
@end

@implementation QuantapHTTPFetchSessionDelegate

- (instancetype)init {
    self = [super init];
    if (self) {
        _active = [NSMutableDictionary dictionary];
    }
    return self;
}

- (QuantapHTTPFetchState*)stateForTask:(NSURLSessionTask*)task {
    @synchronized(self) {
        return self.active[@(task.taskIdentifier)];
    }
}

- (void)finish:(NSURLSessionTask*)task status:(int32_t)status error:(int32_t)error retryAfter:(NSString*)retryAfter {
    QuantapHTTPFetchState* state = nil;
    @synchronized(self) {
        state = self.active[@(task.taskIdentifier)];
        [self.active removeObjectForKey:@(task.taskIdentifier)];
    }
    state.task = nil;
    if (state == nil || state.cb == nullptr || state.queue == nullptr) {
        return;
    }
    enqueueFetchCallback(state.queue, state.cb, state.ctx, status, error, retryAfter, state.body);
}

- (void)URLSession:(NSURLSession*)session
              dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
    QuantapHTTPFetchState* state = [self stateForTask:dataTask];
    if (state == nil) {
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    const int64_t expected = response.expectedContentLength;
    if (expected >= 0 && expected > state.maxBytes) {
        completionHandler(NSURLSessionResponseCancel);
        return;
    }
    completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveData:(NSData*)data {
    QuantapHTTPFetchState* state = [self stateForTask:dataTask];
    if (state == nil) {
        return;
    }
    if (state.body.length + data.length > static_cast<NSUInteger>(state.maxBytes)) {
        [dataTask cancel];
        return;
    }
    [state.body appendData:data];
}

- (void)URLSession:(NSURLSession*)session
                          task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)request
             completionHandler:(void (^)(NSURLRequest* _Nullable))completionHandler {
    QuantapHTTPFetchState* state = [self stateForTask:task];
    if (state == nil || state.noRedirect != 0) {
        completionHandler(nil);
        return;
    }
    NSURL* origURL = task.originalRequest.URL;
    NSURL* prevURL = response.URL;
    NSURL* toURL = request.URL;
    NSString* origStr = origURL.absoluteString;
    NSString* prevStr = prevURL.absoluteString;
    NSString* toStr = toURL.absoluteString;
    if (origStr.length == 0 || prevStr.length == 0 || toStr.length == 0) {
        completionHandler(nil);
        return;
    }
    NSMutableURLRequest* next = [request mutableCopy];
    // Validate DNS off NSURLSession's serial delegate queue so one slow lookup never stalls other fetches.
    dispatch_async(redirectCheckQueue(), ^{
      int toPrivate = -1;
      const bool sameOriginAsOriginal = hostsDifferURLs(prevURL, origURL) == 0;
      if (redirectTargetAllowedForURLs(prevURL, toURL, &toPrivate) == 0 ||
          (!sameOriginAsOriginal && redirectTargetAllowedForURLs(origURL, toURL, &toPrivate) == 0)) {
          completionHandler(nil);
          return;
      }
      const char* origC = origStr.UTF8String;
      const char* prevC = prevStr.UTF8String;
      const char* toC = toStr.UTF8String;
      if (origC == nullptr || prevC == nullptr || toC == nullptr) {
          completionHandler(nil);
          return;
      }
      for (NSString* name in @[ @"Authorization", @"Cookie", @"Proxy-Authorization" ]) {
          if (quantap_http_fetch_redirect_keeps_header(prevC, toC, name.UTF8String) == 0 ||
              quantap_http_fetch_redirect_keeps_header(origC, toC, name.UTF8String) == 0)
              [next setValue:nil forHTTPHeaderField:name];
      }
      char rewritten[4096];
      NSURL* rewrittenURL = nil;
      if (quantap_http_fetch_redirect_url(prevC, toC, rewritten, (int32_t)sizeof(rewritten)) != 0) {
          NSString* rewrittenStr = [NSString stringWithUTF8String:rewritten];
          rewrittenURL = rewrittenStr != nil ? [NSURL URLWithString:rewrittenStr] : nil;
      }
      if (rewrittenURL == nil) {
          completionHandler(nil);
          return;
      }
      NSString* midStr = rewrittenURL.absoluteString;
      const char* midC = midStr.UTF8String;
      rewrittenURL = nil;
      if (midC != nullptr &&
          quantap_http_fetch_redirect_url(origC, midC, rewritten, (int32_t)sizeof(rewritten)) != 0) {
          NSString* rewrittenStr = [NSString stringWithUTF8String:rewritten];
          rewrittenURL = rewrittenStr != nil ? [NSURL URLWithString:rewrittenStr] : nil;
      }
      if (rewrittenURL == nil) {
          completionHandler(nil);
          return;
      }
      next.URL = rewrittenURL;
      completionHandler(next);
    });
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error {
    QuantapHTTPFetchState* state = [self stateForTask:task];
    if (state == nil) {
        return;
    }
    NSHTTPURLResponse* http = [task.response isKindOfClass:[NSHTTPURLResponse class]]
                                  ? (NSHTTPURLResponse*)task.response
                                  : nil;
    const int32_t status = http != nil ? static_cast<int32_t>(http.statusCode) : 0;
    const int32_t errCode = error != nil ? static_cast<int32_t>(error.code) : 0;
    const int32_t ok = (error == nil && status >= 200 && status < 300) ? 0 : (errCode != 0 ? errCode : status);
    NSString* retryAfter = http != nil ? [http valueForHTTPHeaderField:@"Retry-After"] : nil;
    [self finish:task status:status error:ok retryAfter:retryAfter];
}

@end

namespace {

dispatch_queue_t redirectCheckQueue() {
    static dispatch_queue_t queue = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      queue = dispatch_queue_create("com.quantap.http.redirect", DISPATCH_QUEUE_CONCURRENT);
    });
    return queue;
}

QuantapHTTPFetchSessionDelegate* sharedDelegate() {
    static QuantapHTTPFetchSessionDelegate* delegate = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      delegate = [[QuantapHTTPFetchSessionDelegate alloc] init];
    });
    return delegate;
}

NSURLSession* sharedSession() {
    static NSURLSession* session = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      NSURLSessionConfiguration* config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
      config.timeoutIntervalForResource = 60.0;
      session = [NSURLSession sessionWithConfiguration:config
                                              delegate:sharedDelegate()
                                         delegateQueue:nil];
    });
    return session;
}

NSArray<NSString*>* headerLines(NSString* headers) {
    if (headers.length == 0) {
        return @[];
    }
    NSString* normalized = [headers stringByReplacingOccurrencesOfString:@"\r\n" withString:@"\n"];
    return [normalized componentsSeparatedByString:@"\n"];
}

void applyHeaders(NSString* headers, NSMutableURLRequest* request) {
    for (NSString* line in headerLines(headers)) {
        if ([line containsString:@"\r"]) {
            continue;
        }
        NSRange colon = [line rangeOfString:@":"];
        if (colon.location == NSNotFound) {
            continue;
        }
        NSString* name = [[line substringToIndex:colon.location] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
        NSString* value = [[line substringFromIndex:colon.location + 1] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
        if (name.length > 0) {
            [request setValue:value forHTTPHeaderField:name];
        }
    }
}

NSMutableURLRequest* makeGETRequest(NSURL* url, const char* headers) {
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
    request.HTTPMethod = @"GET";
    if (headers != nullptr && headers[0] != '\0')
        applyHeaders([NSString stringWithUTF8String:headers], request);
    return request;
}
bool secretQueryName(NSString* name) {
    NSString* lower = name.lowercaseString;
    return [lower isEqualToString:@"api_key"] ||
           [lower isEqualToString:@"apikey"] ||
           [lower isEqualToString:@"token"] ||
           [lower isEqualToString:@"access_token"] ||
           [lower isEqualToString:@"key"] ||
           [lower isEqualToString:@"secret"] ||
           [lower isEqualToString:@"auth"] ||
           [lower isEqualToString:@"sig"] ||
           [lower isEqualToString:@"signature"] ||
           [lower isEqualToString:@"session"];
}
int effectivePort(NSURL* url) {
    if (url.port != nil) return url.port.intValue;
    NSString* scheme = url.scheme.lowercaseString;
    if ([scheme isEqualToString:@"http"]) return 80;
    if ([scheme isEqualToString:@"https"]) return 443;
    return -1;
}
NSString* safeUTF8(const char* s) {
    return s != nullptr ? [NSString stringWithUTF8String:s] : nil;
}

bool isPrivateOrLoopbackIPv4(uint32_t ip) {
    if ((ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 24) == 0) return true;
    if ((ip & 0xffc00000u) == 0x64400000u) return true;  // 100.64.0.0/10
    if ((ip >> 20) == ((172u << 4) | 1u)) return true;   // 172.16.0.0/12
    if ((ip >> 16) == ((192u << 8) | 168u)) return true; // 192.168.0.0/16
    if ((ip >> 16) == ((169u << 8) | 254u)) return true; // 169.254.0.0/16
    if ((ip >> 28) >= 14u) return true;                  // 224.0.0.0/4 multicast + 240.0.0.0/4 reserved
    return false;
}

bool isPrivateOrLoopbackIPv6(const struct in6_addr& v6) {
    const uint8_t* b = v6.s6_addr;
    bool isLoopback = true;
    for (int i = 0; i < 15; ++i) {
        if (b[i] != 0) isLoopback = false;
    }
    if (isLoopback && (b[15] == 0 || b[15] == 1)) return true;
    if ((b[0] & 0xfe) == 0xfc) return true;                                        // fc00::/7
    if (b[0] == 0xfe && (b[1] & 0xc0) == 0x80) return true;                        // fe80::/10
    if (b[0] == 0xfe && (b[1] & 0xc0) == 0xc0) return true;                        // fec0::/10 site-local
    if (b[0] == 0xff) return true;                                                 // ff00::/8 multicast
    if (b[0] == 0x20 && b[1] == 0x02) return true;                                 // 2002::/16 6to4
    if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0 && b[3] == 0) return true;       // 2001::/32 Teredo
    if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b) return true; // 64:ff9b::/96 NAT64
    // ::/96 IPv4-compatible and ::ffff:0:0/96 IPv4-mapped.
    if (b[0] == 0 && b[1] == 0 && b[2] == 0 && b[3] == 0 &&
        b[4] == 0 && b[5] == 0 && b[6] == 0 && b[7] == 0 &&
        b[8] == 0 && b[9] == 0 &&
        ((b[10] == 0 && b[11] == 0) || (b[10] == 0xff && b[11] == 0xff))) {
        const uint32_t ip = (static_cast<uint32_t>(b[12]) << 24) |
                            (static_cast<uint32_t>(b[13]) << 16) |
                            (static_cast<uint32_t>(b[14]) << 8) |
                            static_cast<uint32_t>(b[15]);
        return isPrivateOrLoopbackIPv4(ip);
    }
    return false;
}

std::string normalizeHost(NSString* host) {
    if (host.length == 0) return {};
    const char* raw = host.lowercaseString.UTF8String;
    if (raw == nullptr) return {};
    std::string s(raw);
    if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
        s = s.substr(1, s.size() - 2);
    }
    const size_t pct = s.find('%');
    if (pct != std::string::npos) {
        s.resize(pct);
    }
    while (!s.empty() && s.back() == '.') {
        s.pop_back();
    }
    return s;
}

bool hasLocalHostnameSuffix(const std::string& host) {
    if (host.empty()) return true;
    if (host == "localhost") return true;
    auto endsWith = [&](const char* suffix) {
        const size_t n = std::strlen(suffix);
        return host.size() >= n && host.compare(host.size() - n, n, suffix) == 0;
    };
    return endsWith(".localhost") || endsWith(".local") || endsWith(".internal");
}

bool hostHasPrivateAddress(NSString* host, bool failClosedOnUnresolved) {
    const std::string norm = normalizeHost(host);
    if (norm.empty()) return true;
    if (hasLocalHostnameSuffix(norm)) return true;
    struct in_addr v4Pton{};
    struct in_addr v4Aton{};
    const bool hasPton = inet_pton(AF_INET, norm.c_str(), &v4Pton) == 1;
    const bool hasAton = inet_aton(norm.c_str(), &v4Aton) == 1;
    if (hasPton || hasAton) {
        if (hasPton && isPrivateOrLoopbackIPv4(ntohl(v4Pton.s_addr))) return true;
        if (hasAton && isPrivateOrLoopbackIPv4(ntohl(v4Aton.s_addr))) return true;
        // Ambiguous octal/decimal IPv4 literal (macOS inet_pton vs inet_aton differential).
        if (hasPton && hasAton && v4Pton.s_addr != v4Aton.s_addr) return true;
        return false;
    }
    struct in6_addr v6{};
    if (inet_pton(AF_INET6, norm.c_str(), &v6) == 1) {
        return isPrivateOrLoopbackIPv6(v6);
    }
#ifdef QUANTAP_FUZZ_SKIP_DNS
    (void)failClosedOnUnresolved;
    return false;
#else
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    if (getaddrinfo(norm.c_str(), nullptr, &hints, &res) != 0 || res == nullptr) {
        return failClosedOnUnresolved;
    }
    bool blocked = false;
    bool sawAny = false;
    for (struct addrinfo* it = res; it != nullptr; it = it->ai_next) {
        sawAny = true;
        if (it->ai_family == AF_INET && it->ai_addrlen >= sizeof(struct sockaddr_in)) {
            const auto* sin = reinterpret_cast<const struct sockaddr_in*>(it->ai_addr);
            if (isPrivateOrLoopbackIPv4(ntohl(sin->sin_addr.s_addr))) {
                blocked = true;
                break;
            }
        } else if (it->ai_family == AF_INET6 && it->ai_addrlen >= sizeof(struct sockaddr_in6)) {
            const auto* sin6 = reinterpret_cast<const struct sockaddr_in6*>(it->ai_addr);
            if (isPrivateOrLoopbackIPv6(sin6->sin6_addr)) {
                blocked = true;
                break;
            }
        } else {
            blocked = true;
            break;
        }
    }
    freeaddrinfo(res);
    if (!sawAny) return failClosedOnUnresolved;
    return blocked;
#endif
}

int hostsDifferURLs(NSURL* from, NSURL* to) {
    NSString* s1 = from.scheme.lowercaseString;
    NSString* s2 = to.scheme.lowercaseString;
    NSString* a = from.host.lowercaseString;
    NSString* b = to.host.lowercaseString;
    if (s1.length == 0 || s2.length == 0 || a.length == 0 || b.length == 0) return 1;
    if (![s1 isEqualToString:s2] || ![a isEqualToString:b]) return 1;
    return effectivePort(from) != effectivePort(to) ? 1 : 0;
}

int redirectTargetAllowedForURLs(NSURL* fromURL, NSURL* toURL, int* cachedToPrivate) {
    if (fromURL == nil || toURL == nil) return 0;
    NSString* fromScheme = fromURL.scheme.lowercaseString;
    NSString* toScheme = toURL.scheme.lowercaseString;
    if (!([toScheme isEqualToString:@"http"] || [toScheme isEqualToString:@"https"])) {
        return 0;
    }
    if ([fromScheme isEqualToString:@"https"] && [toScheme isEqualToString:@"http"]) {
        return 0;
    }
    if (hostsDifferURLs(fromURL, toURL) == 0) {
        return 1;
    }
    if (hostHasPrivateAddress(fromURL.host, false)) {
        return 1;
    }
    int toPrivate = cachedToPrivate != nullptr ? *cachedToPrivate : -1;
    if (toPrivate < 0) {
        toPrivate = hostHasPrivateAddress(toURL.host, true) ? 1 : 0;
        if (cachedToPrivate != nullptr) *cachedToPrivate = toPrivate;
    }
    return toPrivate != 0 ? 0 : 1;
}

int hostsDiffer(const char* fromURL, const char* toURL) {
    NSString* fromStr = safeUTF8(fromURL);
    NSString* toStr = safeUTF8(toURL);
    NSURL* from = fromStr != nil ? [NSURL URLWithString:fromStr] : nil;
    NSURL* to = toStr != nil ? [NSURL URLWithString:toStr] : nil;
    return hostsDifferURLs(from, to);
}
int copyCString(const char* bytes, char* out, int32_t cap) {
    if (bytes == nullptr || bytes[0] == '\0' || out == nullptr || cap <= 1) return 0;
    const size_t n = std::strlen(bytes);
    if ((int32_t)n >= cap) return 0;
    std::memcpy(out, bytes, n + 1);
    return 1;
}

void reject(dispatch_queue_t queue, QuantapHTTPFetchCallback cb, void* ctx, int32_t code) {
    enqueueFetchCallback(queue, cb, ctx, 0, code, nil, nil);
}

int64_t startFetch(
    NSURLRequest* request, double timeoutSeconds, int32_t maxBytes, int32_t noRedirect,
    dispatch_queue_t queue, QuantapHTTPFetchCallback cb, void* ctx) {
    if (request.URL == nil || cb == nullptr || queue == nullptr || maxBytes <= 0) {
        reject(queue, cb, ctx, EINVAL);
        return 0;
    }
    NSMutableURLRequest* mutableRequest = [request mutableCopy];
    if (timeoutSeconds > 0) mutableRequest.timeoutInterval = timeoutSeconds;
    NSURLSessionDataTask* task = [sharedSession() dataTaskWithRequest:mutableRequest];
    QuantapHTTPFetchState* state = [[QuantapHTTPFetchState alloc] init];
    state.queue = queue;
    state.cb = cb;
    state.ctx = ctx;
    state.maxBytes = maxBytes;
    state.noRedirect = noRedirect;
    state.body = [NSMutableData data];
    state.task = task;
    const int64_t taskID = static_cast<int64_t>(task.taskIdentifier);
    @synchronized(sharedDelegate()) {
        sharedDelegate().active[@(task.taskIdentifier)] = state;
    }
    [task resume];
    return taskID;
}

NSURL* parseURLOrReject(const char* url_cstr, dispatch_queue_t queue, QuantapHTTPFetchCallback cb, void* ctx) {
    NSString* urlStr = safeUTF8(url_cstr);
    NSURL* url = urlStr != nil ? [NSURL URLWithString:urlStr] : nil;
    NSString* scheme = url.scheme.lowercaseString;
    if (url == nil || url.host.length == 0 ||
        !([scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"])) {
        reject(queue, cb, ctx, EINVAL);
        return nil;
    }
    return url;
}

} // namespace

extern "C" void quantap_http_fetch_get(
    const char* url_cstr,
    const char* headers,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    dispatch_queue_t queue,
    QuantapHTTPFetchCallback cb,
    void* ctx) {
    NSURL* url = parseURLOrReject(url_cstr, queue, cb, ctx);
    if (url == nil) return;
    startFetch(makeGETRequest(url, headers), timeout_seconds, max_bytes, no_redirect, queue, cb, ctx);
}

extern "C" int quantap_http_fetch_get_header_value(
    const char* headers, const char* name, char* out, int32_t cap) {
    if (out == nullptr || cap <= 1 || name == nullptr) return 0;
    out[0] = '\0';
    NSString* headerName = safeUTF8(name);
    if (headerName == nil) return 0;
    NSMutableURLRequest* request = makeGETRequest([NSURL URLWithString:@"https://example.test/"], headers);
    return copyCString([request valueForHTTPHeaderField:headerName].UTF8String, out, cap);
}
extern "C" int quantap_http_fetch_redirect_keeps_header(
    const char* from_url, const char* to_url, const char* name) {
    if (name == nullptr) return 0;
    if (hostsDiffer(from_url, to_url) == 0) return 1;
    NSString* header = safeUTF8(name);
    if (header == nil) return 0;
    if ([header caseInsensitiveCompare:@"Authorization"] == NSOrderedSame) return 0;
    if ([header caseInsensitiveCompare:@"Cookie"] == NSOrderedSame) return 0;
    if ([header caseInsensitiveCompare:@"Proxy-Authorization"] == NSOrderedSame) return 0;
    return 1;
}
extern "C" int quantap_http_fetch_redirect_target_allowed(
    const char* from_url, const char* to_url) {
    NSString* fromStr = safeUTF8(from_url);
    NSString* toStr = safeUTF8(to_url);
    NSURL* fromURL = fromStr != nil ? [NSURL URLWithString:fromStr] : nil;
    NSURL* toURL = toStr != nil ? [NSURL URLWithString:toStr] : nil;
    int toPrivate = -1;
    return redirectTargetAllowedForURLs(fromURL, toURL, &toPrivate);
}

extern "C" int quantap_http_fetch_redirect_url(
    const char* from_url, const char* to_url, char* out, int32_t cap) {
    if (out == nullptr || cap <= 1 || to_url == nullptr) return 0;
    out[0] = '\0';
    NSString* toStr = safeUTF8(to_url);
    if (toStr == nil) return 0;
    if (hostsDiffer(from_url, to_url) == 0) return copyCString(to_url, out, cap);
    NSURLComponents* parts = [NSURLComponents componentsWithString:toStr];
    if (parts == nil) return 0;
    NSMutableArray<NSURLQueryItem*>* kept = [NSMutableArray array];
    for (NSURLQueryItem* item in parts.queryItems) {
        if (!secretQueryName(item.name)) [kept addObject:item];
    }
    parts.queryItems = kept.count > 0 ? kept : nil;
    return copyCString(parts.string.UTF8String, out, cap);
}

extern "C" void quantap_http_fetch_post(
    const char* url_cstr,
    const char* headers,
    const uint8_t* body,
    int32_t body_len,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    dispatch_queue_t queue,
    QuantapHTTPFetchCallback cb,
    void* ctx) {
    NSURL* url = parseURLOrReject(url_cstr, queue, cb, ctx);
    if (url == nil) return;
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
    request.HTTPMethod = @"POST";
    applyHeaders(headers != nullptr ? [NSString stringWithUTF8String:headers] : @"", request);
    if (body != nullptr && body_len > 0) {
        request.HTTPBody = [NSData dataWithBytes:body length:static_cast<NSUInteger>(body_len)];
    }
    startFetch(request, timeout_seconds, max_bytes, no_redirect, queue, cb, ctx);
}

extern "C" int64_t quantap_http_fetch_start(
    int32_t is_post,
    const char* url_cstr,
    const char* headers,
    const uint8_t* body,
    int32_t body_len,
    double timeout_seconds,
    int32_t max_bytes,
    int32_t no_redirect,
    dispatch_queue_t queue,
    QuantapHTTPFetchCallback cb,
    void* ctx) {
    NSURL* url = parseURLOrReject(url_cstr, queue, cb, ctx);
    if (url == nil) return 0;
    if (is_post != 0) {
        NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
        request.HTTPMethod = @"POST";
        applyHeaders(headers != nullptr ? [NSString stringWithUTF8String:headers] : @"", request);
        if (body != nullptr && body_len > 0) {
            request.HTTPBody = [NSData dataWithBytes:body length:static_cast<NSUInteger>(body_len)];
        }
        return startFetch(request, timeout_seconds, max_bytes, no_redirect, queue, cb, ctx);
    }
    return startFetch(makeGETRequest(url, headers), timeout_seconds, max_bytes, no_redirect, queue, cb, ctx);
}

extern "C" void quantap_http_fetch_cancel(int64_t task_id) {
    if (task_id <= 0) return;
    NSURLSessionDataTask* task = nil;
    @synchronized(sharedDelegate()) {
        QuantapHTTPFetchState* state = sharedDelegate().active[@(static_cast<NSUInteger>(task_id))];
        task = state.task;
    }
    [task cancel];
}
