#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "NativeTestAssert.hpp"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "SourceToSink.h"
#include "SourceToSinkClockTest.h"
#include "AlbumBadgeHuntHintBridge.h"
#include "HostPipeCommitCallbacks.h"

namespace {

size_t gShardIndex = 0;
size_t gShardCount = 1;
size_t gSelfShardOrdinal = 0;

void resetProcessState() {
    quantap_sourcesink_test_set_native_runner(1);
    quantap_source_to_sink_test_clear_slots();
    quantap_source_to_sink_test_set_chrome(nullptr, nullptr);
    quantap_session_orch_reset();
    quantap_play_path_clear();
    quantap_grid_hunt_set_album_badge_hint(quantapAlbumBadgeHintNone);
    quantap_host_pipe_commit_callbacks_register(nullptr);
    quantap_host_pipe_drain_pending_performs();
}

bool parseShard(const char* arg, size_t* outIndex, size_t* outCount) {
    if (arg == nullptr) {
        return false;
    }
    char* slash = nullptr;
    const unsigned long idx = std::strtoul(arg, &slash, 10);
    if (slash == arg || slash == nullptr || *slash != '/') {
        return false;
    }
    char* end = nullptr;
    const unsigned long cnt = std::strtoul(slash + 1, &end, 10);
    if (end == slash + 1 || end == nullptr || *end != '\0' || cnt == 0 || idx >= cnt) {
        return false;
    }
    *outIndex = static_cast<size_t>(idx);
    *outCount = static_cast<size_t>(cnt);
    return true;
}

// Pure CPU-headroom wall-clock budgets that move when the host is busy;
// the runner skips them during parallel sanitizer shards.
bool wallDeadlineTest(const char* name) {
    if (name == nullptr) {
        return false;
    }
    return std::strcmp(name, "DSPCPUHeadroomTests") == 0 ||
           std::strcmp(name, "DSPFullPathHighRatePerfTests") == 0 ||
           std::strcmp(name, "DSPToneGraphicRateTests") == 0;
}

bool matchesFilter(const char* beltName, const char* filter) {
    if (filter == nullptr || filter[0] == '\0') {
        return true;
    }
    const char* cur = filter;
    while (*cur != '\0') {
        const char* bar = std::strchr(cur, '|');
        const size_t len = bar != nullptr ? static_cast<size_t>(bar - cur) : std::strlen(cur);
        if (len > 0) {
            char token[128] = {};
            const size_t copyLen = len < sizeof(token) - 1 ? len : sizeof(token) - 1;
            std::memcpy(token, cur, copyLen);
            if (std::strstr(beltName, token) != nullptr) {
                return true;
            }
        }
        if (bar == nullptr) {
            break;
        }
        cur = bar + 1;
    }
    return false;
}

} // namespace

namespace quantap::native_test {

size_t currentShardIndex() { return gShardIndex; }
size_t currentShardCount() { return gShardCount; }

bool claimSelfShardCase() {
    const size_t ord = gSelfShardOrdinal++;
    const size_t bucket = (ord + (ord / gShardCount)) % gShardCount;
    if (bucket != gShardIndex) {
        return false;
    }
    resetProcessState();
    return true;
}

} // namespace quantap::native_test

int main(int argc, char** argv) {
    size_t shardIndex = 0;
    size_t shardCount = 1;
    const char* filter = std::getenv("QUANTAP_NATIVE_TEST_FILTER");
    const char* exclude = std::getenv("QUANTAP_NATIVE_TEST_EXCLUDE");
    const char* trace = std::getenv("QUANTAP_NATIVE_TEST_TRACE");
    const bool traceTests = trace != nullptr && std::strcmp(trace, "1") == 0;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--shard") == 0 && i + 1 < argc) {
            if (!parseShard(argv[++i], &shardIndex, &shardCount)) {
                std::fprintf(stderr, "native-cpp-tests: invalid --shard '%s'\n", argv[i]);
                return 2;
            }
        } else if (std::strcmp(argv[i], "--filter") == 0 && i + 1 < argc) {
            filter = argv[++i];
        } else if (std::strcmp(argv[i], "--exclude") == 0 && i + 1 < argc) {
            exclude = argv[++i];
        } else {
            std::fprintf(stderr, "native-cpp-tests: unknown arg '%s'\n", argv[i]);
            return 2;
        }
    }
    // skip: parallel shards. only: the serial section after those shards.
    // Unset runs every test (a one-process invocation is already serial).
    const char* deadlinePhase = std::getenv("QUANTAP_NATIVE_DEADLINE_PHASE");
    const bool deadlineOnly = deadlinePhase != nullptr && std::strcmp(deadlinePhase, "only") == 0;
    const bool deadlineSkip = deadlinePhase != nullptr && std::strcmp(deadlinePhase, "skip") == 0;
    if (deadlineOnly) {
        shardIndex = 0;
        shardCount = 1;
    }
    gShardIndex = shardIndex;
    gShardCount = shardCount;

    auto& tests = quantap::native_test::registeredTests();
    std::sort(tests.begin(), tests.end(), [](const auto& a, const auto& b) {
        return std::strcmp(a.name, b.name) < 0;
    });

    int failures = 0;
    size_t executed = 0;
    for (size_t i = 0; i < tests.size(); ++i) {
        const auto& test = tests[i];
        const bool deadline = wallDeadlineTest(test.name);
        if (deadlineOnly && !deadline) {
            continue;
        }
        if (deadlineSkip && deadline) {
            continue;
        }
        if (!matchesFilter(test.name, filter)) {
            continue;
        }
        if (exclude != nullptr && exclude[0] != '\0' && matchesFilter(test.name, exclude)) {
            continue;
        }
        if (!test.selfSharded && (i % shardCount) != shardIndex) {
            continue;
        }
        resetProcessState();
        if (traceTests) {
            std::fprintf(stderr, "test-start: %s\n", test.name);
            std::fflush(stderr);
        }
        const int countBefore = quantap::native_test::failureCount();
        const int ret = test.run();
        const int countDelta = quantap::native_test::failureCount() - countBefore;
        const int testFailures = ret > countDelta ? ret : countDelta;
        if (testFailures != 0) {
            std::fprintf(
                stderr, "native-cpp-tests: FAIL %s (%d)\n", test.name, testFailures);
            failures += testFailures;
        }
        ++executed;
    }

    if (failures == 0) {
        if (shardCount == 1) {
            std::fprintf(stderr, "native-cpp-tests: pass (%zu tests)\n", executed);
        }
        return 0;
    }
    std::fprintf(stderr, "native-cpp-tests: %d failure(s) (shard %zu/%zu)\n", failures, shardIndex, shardCount);
    return 1;
}
