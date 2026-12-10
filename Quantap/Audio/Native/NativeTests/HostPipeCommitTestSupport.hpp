#pragma once

#include "HostPipeCommitCallbacks.h"
#include "PackedPipeRebuildSession.h"

#include <string>
#include <utility>
#include <vector>

struct HostPipeCommitTestLog {
    std::vector<int32_t> samples;
    std::vector<int32_t> actions;
    std::vector<std::pair<std::string, int32_t>> prefsInt;
    std::vector<std::string> texts;
};

inline void hostPipeCommitFillNestedDefaults(int32_t kind, void* facts) {
    if (kind == quantapHostSamplePackedRebuild) {
        auto* f = static_cast<QuantapPackedPipeRebuildSession*>(facts);
        f->lifecycleBlocks = 1;
        f->targetRateOK = 0;
    }
}

inline void hostPipeCommitLogPerform(void* ctx, int32_t action) {
    static_cast<HostPipeCommitTestLog*>(ctx)->actions.push_back(action);
}

inline void hostPipeCommitLogPrefsWrite(
    void* ctx, const char* key, int32_t, const QuantapPrefsValue* value) {
    if (key == nullptr || value == nullptr) {
        return;
    }
    static_cast<HostPipeCommitTestLog*>(ctx)->prefsInt.push_back({key, value->intValue});
}

inline void hostPipeCommitLogSetText(void* ctx, int32_t, const char* text) {
    if (text != nullptr) {
        static_cast<HostPipeCommitTestLog*>(ctx)->texts.push_back(text);
    }
}

inline void hostPipeCommitInstall(const QuantapHostPipeCommitCallbacks& cb) {
    quantap_host_pipe_commit_callbacks_register(&cb);
}
