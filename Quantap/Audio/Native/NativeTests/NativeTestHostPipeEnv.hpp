#pragma once

#include "HostPipeCommitTestSupport.hpp"

struct NativeTestHostPipeEnv {
    HostPipeCommitTestLog log;
    QuantapHostPipeCommitCallbacks cb{};

    void installLogPipe() {
        cb.perform = hostPipeCommitLogPerform;
        cb.prefsWrite = hostPipeCommitLogPrefsWrite;
        cb.setText = hostPipeCommitLogSetText;
        hostPipeCommitInstall(cb);
    }

    void install(const QuantapHostPipeCommitCallbacks& full) {
        cb = full;
        hostPipeCommitInstall(cb);
    }
};
