#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace quantap::httpWire::read {

constexpr int32_t kMaxHeaderBytes = 65536;
constexpr int32_t kMaxBodyBytes = 512000;
constexpr double kHeaderDeadlineSeconds = 5.0;
constexpr int32_t kReceiveChunkBytes = 65536;
constexpr int32_t kMaxPendingConnections = 32;
constexpr int32_t kMaxPendingPerIP = 8;

constexpr int32_t kHeaderTerminatorLen = 4;

enum class RejectReason : int32_t {
    kHeaderTooLarge = 0,
    kMalformedHead = 1,
    kBodyTooLarge = 2,
    kDeadline = 3,
    kClosed = 4,
    kTooManyPending = 5,
};

enum class MethodKind : int32_t {
    kGet = 0,
    kHead = 1,
    kPost = 2,
    kOther = 3,
};

struct Cursor {
    int32_t mScannedCount = 0;
    int32_t mHeaderEndOffset = -1;
};

struct ParsedHead {
    MethodKind mMethod = MethodKind::kOther;
    std::string mMethodOther;
    std::string mPath;
    std::vector<std::pair<std::string, std::string>> mHeaders;
    int32_t mDeclaredContentLength = 0;
    /// Token was not a single non-negative integer, or two lengths disagreed.
    bool mContentLengthMalformed = false;
};

enum class VerdictKind {
    kNeedMore,
    kRequest,
    kReject,
};

struct Verdict {
    VerdictKind mKind = VerdictKind::kNeedMore;
    RejectReason mReject = RejectReason::kClosed;
    ParsedHead mHead;
    std::vector<uint8_t> mBody;
};

bool admitsPending(int32_t pending);

void cursorInit(Cursor* cursor);

/// Returns 1 when CRLFCRLF is found; `*outOffset` is the byte index of `\r`.
int32_t headerEndOffset(const uint8_t* data, int32_t len, Cursor* cursor, int32_t* outOffset);

Verdict verdict(const uint8_t* data, int32_t len, Cursor* cursor);

MethodKind parseMethodToken(const std::string& token, std::string* methodOtherOut);

/// NUL-separated name/value pairs with a trailing sentinel (C wire layout).
void packHeaderPairs(
    const std::vector<std::pair<std::string, std::string>>& headers,
    char* out,
    int32_t cap);

} // namespace quantap::httpWire::read
