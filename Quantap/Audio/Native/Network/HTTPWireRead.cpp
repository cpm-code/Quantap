#include "HTTPWireRead.hpp"
#include "TextOps.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace quantap::httpWire::read {
namespace {

using quantap::textOps::isLineWs;
using quantap::textOps::trim;

constexpr uint8_t kTerminator[] = {'\r', '\n', '\r', '\n'};

/// Whole-token decimal length; values > body cap return cap+1 so verdict rejects.
int32_t declaredContentLength(const std::string& text, bool* malformed) {
    if (malformed != nullptr) {
        *malformed = false;
    }
    if (text.empty() || std::isdigit(static_cast<unsigned char>(text[0])) == 0) {
        if (malformed != nullptr) {
            *malformed = true;
        }
        return 0;
    }
    errno = 0;
    char* end = nullptr;
    const long long parsed = std::strtoll(text.c_str(), &end, 10);
    if (end == text.c_str() || end == nullptr || *end != '\0' || errno == ERANGE || parsed < 0) {
        if (malformed != nullptr) {
            *malformed = true;
        }
        return 0;
    }
    if (parsed > static_cast<long long>(kMaxBodyBytes)) {
        return kMaxBodyBytes + 1;
    }
    return static_cast<int32_t>(parsed);
}

int32_t findHeaderEnd(const uint8_t* data, int32_t len, Cursor* cursor) {
    if (cursor->mHeaderEndOffset >= 0) {
        return cursor->mHeaderEndOffset;
    }
    const int32_t overlap = kHeaderTerminatorLen - 1;
    const int32_t from = std::max(0, cursor->mScannedCount - overlap);
    if (from >= len) {
        cursor->mScannedCount = len;
        return -1;
    }
    for (int32_t i = from; i + kHeaderTerminatorLen <= len; ++i) {
        if (std::memcmp(data + i, kTerminator, kHeaderTerminatorLen) == 0) {
            cursor->mHeaderEndOffset = i;
            return i;
        }
    }
    cursor->mScannedCount = len;
    return -1;
}

ParsedHead* parseHead(const uint8_t* headerData, int32_t headerLen, ParsedHead* out) {
    if (headerLen <= 0) {
        return nullptr;
    }
    std::string headerText(reinterpret_cast<const char*>(headerData), static_cast<size_t>(headerLen));
    size_t pos = 0;
    size_t lineEnd = headerText.find("\r\n");
    std::string requestLine;
    if (lineEnd == std::string::npos) {
        // `headerLen` stops at `\r\n\r\n`, so a headerless request has no trailing `\r\n`.
        requestLine = headerText;
        pos = headerText.size();
    } else {
        requestLine = headerText.substr(0, lineEnd);
        pos = lineEnd + 2;
    }

    size_t firstSpace = requestLine.find(' ');
    if (firstSpace == std::string::npos) {
        return nullptr;
    }
    size_t secondSpace = requestLine.find(' ', firstSpace + 1);
    std::string rawPath;
    if (secondSpace == std::string::npos) {
        rawPath = requestLine.substr(firstSpace + 1);
    } else {
        rawPath = requestLine.substr(firstSpace + 1, secondSpace - firstSpace - 1);
    }
    const std::string methodToken = requestLine.substr(0, firstSpace);
    const size_t query = rawPath.find('?');
    if (query != std::string::npos) {
        rawPath.resize(query);
    }

    out->mMethod = parseMethodToken(methodToken, &out->mMethodOther);
    out->mPath = rawPath;
    out->mHeaders.clear();
    bool contentLengthConflict = false;

    while (pos < headerText.size()) {
        lineEnd = headerText.find("\r\n", pos);
        std::string line;
        if (lineEnd == std::string::npos) {
            // Last header line has no trailing `\r\n` before `\r\n\r\n`.
            line = headerText.substr(pos);
            pos = headerText.size();
        } else {
            if (lineEnd == pos) {
                break;
            }
            line = headerText.substr(pos, lineEnd - pos);
            pos = lineEnd + 2;
        }
        const size_t colon = line.find(':');
        // RFC 9112 §5.1: require ':' with no whitespace immediately before it.
        if (colon == std::string::npos || colon == 0 || isLineWs(line[colon - 1])) {
            return nullptr;
        }
        std::string key = std::string(trim(line.substr(0, colon), isLineWs));
        std::string value = std::string(trim(line.substr(colon + 1), isLineWs));
        for (char& c : key) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (key == "transfer-encoding") {
            contentLengthConflict = true;
        }
        if (key == "content-length") {
            for (const auto& pair : out->mHeaders) {
                if (pair.first == key && pair.second != value) {
                    contentLengthConflict = true;
                }
            }
        }
        bool replaced = false;
        for (auto& pair : out->mHeaders) {
            if (pair.first == key) {
                pair.second = value;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            out->mHeaders.emplace_back(key, value);
        }
    }

    out->mDeclaredContentLength = 0;
    out->mContentLengthMalformed = contentLengthConflict;
    if (!contentLengthConflict) {
        for (const auto& pair : out->mHeaders) {
            if (pair.first == "content-length") {
                bool bad = false;
                out->mDeclaredContentLength = declaredContentLength(pair.second, &bad);
                out->mContentLengthMalformed = bad;
                break;
            }
        }
    }
    return out;
}

bool validUtf8(const uint8_t* data, int32_t len) {
    int32_t i = 0;
    while (i < len) {
        const uint8_t c = data[i];
        if (c <= 0x7F) {
            if ((c < 0x20 && c != '\t' && c != '\r' && c != '\n') || c == 0x7F) {
                return false;
            }
            ++i;
            continue;
        }
        if (c >= 0xC2 && c <= 0xDF) {
            if (i + 1 >= len || (data[i + 1] & 0xC0) != 0x80) {
                return false;
            }
            i += 2;
            continue;
        }
        if (c >= 0xE0 && c <= 0xEF) {
            if (i + 2 >= len || (data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80) {
                return false;
            }
            if ((c == 0xE0 && data[i + 1] < 0xA0) || (c == 0xED && data[i + 1] >= 0xA0)) {
                return false;
            }
            i += 3;
            continue;
        }
        if (c >= 0xF0 && c <= 0xF4) {
            if (i + 3 >= len || (data[i + 1] & 0xC0) != 0x80 || (data[i + 2] & 0xC0) != 0x80 || (data[i + 3] & 0xC0) != 0x80) {
                return false;
            }
            if ((c == 0xF0 && data[i + 1] < 0x90) || (c == 0xF4 && data[i + 1] > 0x8F)) {
                return false;
            }
            i += 4;
            continue;
        }
        return false;
    }
    return true;
}

} // namespace

bool admitsPending(int32_t pending) {
    return pending < kMaxPendingConnections;
}

void cursorInit(Cursor* cursor) {
    if (cursor == nullptr) {
        return;
    }
    cursor->mScannedCount = 0;
    cursor->mHeaderEndOffset = -1;
}

int32_t headerEndOffset(const uint8_t* data, int32_t len, Cursor* cursor, int32_t* outOffset) {
    if (cursor == nullptr || outOffset == nullptr) {
        return 0;
    }
    const int32_t end = findHeaderEnd(data, len, cursor);
    if (end < 0) {
        return 0;
    }
    *outOffset = end;
    return 1;
}

MethodKind parseMethodToken(const std::string& token, std::string* methodOtherOut) {
    const std::string tokenUpper = quantap::textOps::upper(trim(token, isLineWs));
    if (tokenUpper == "GET") {
        return MethodKind::kGet;
    }
    if (tokenUpper == "HEAD") {
        return MethodKind::kHead;
    }
    if (tokenUpper == "POST") {
        return MethodKind::kPost;
    }
    if (methodOtherOut != nullptr) {
        *methodOtherOut = tokenUpper.empty() ? token : tokenUpper;
    }
    return MethodKind::kOther;
}

Verdict verdict(const uint8_t* data, int32_t len, Cursor* cursor) {
    Verdict out;
    if (data == nullptr || len < 0 || cursor == nullptr) {
        out.mKind = VerdictKind::kReject;
        out.mReject = RejectReason::kMalformedHead;
        return out;
    }
    const int32_t headerEnd = findHeaderEnd(data, len, cursor);
    if (headerEnd < 0) {
        out.mKind = len > kMaxHeaderBytes ? VerdictKind::kReject : VerdictKind::kNeedMore;
        if (out.mKind == VerdictKind::kReject) {
            out.mReject = RejectReason::kHeaderTooLarge;
        }
        return out;
    }
    if (headerEnd > kMaxHeaderBytes) {
        out.mKind = VerdictKind::kReject;
        out.mReject = RejectReason::kHeaderTooLarge;
        return out;
    }
    if (!validUtf8(data, headerEnd)) {
        out.mKind = VerdictKind::kReject;
        out.mReject = RejectReason::kMalformedHead;
        return out;
    }
    ParsedHead head;
    if (parseHead(data, headerEnd, &head) == nullptr) {
        out.mKind = VerdictKind::kReject;
        out.mReject = RejectReason::kMalformedHead;
        return out;
    }
    if (head.mContentLengthMalformed) {
        out.mKind = VerdictKind::kReject;
        out.mReject = RejectReason::kMalformedHead;
        return out;
    }
    if (head.mDeclaredContentLength > kMaxBodyBytes) {
        out.mKind = VerdictKind::kReject;
        out.mReject = RejectReason::kBodyTooLarge;
        return out;
    }
    const int32_t bodyStart = headerEnd + kHeaderTerminatorLen;
    const int32_t have = len - bodyStart;
    if (have < head.mDeclaredContentLength) {
        out.mKind = VerdictKind::kNeedMore;
        return out;
    }
    out.mKind = VerdictKind::kRequest;
    out.mHead = std::move(head);
    if (out.mHead.mDeclaredContentLength > 0) {
        out.mBody.assign(data + bodyStart, data + bodyStart + out.mHead.mDeclaredContentLength);
    }
    return out;
}

void packHeaderPairs(
    const std::vector<std::pair<std::string, std::string>>& headers,
    char* out,
    int32_t cap) {
    if (out == nullptr || cap <= 0) {
        return;
    }
    if (cap == 1) {
        out[0] = '\0';
        return;
    }
    int32_t used = 0;
    for (const auto& pair : headers) {
        const size_t keyLen = std::strlen(pair.first.c_str());
        const size_t valLen = std::strlen(pair.second.c_str());
        // Reserve 1 byte for the trailing empty-key '\0' sentinel.
        if (keyLen + 1 + valLen + 1 + 1 > static_cast<size_t>(cap - used)) {
            break;
        }
        std::memcpy(out + used, pair.first.c_str(), keyLen + 1);
        used += static_cast<int32_t>(keyLen + 1);
        std::memcpy(out + used, pair.second.c_str(), valLen + 1);
        used += static_cast<int32_t>(valLen + 1);
    }
    out[used] = '\0';
}

} // namespace quantap::httpWire::read
