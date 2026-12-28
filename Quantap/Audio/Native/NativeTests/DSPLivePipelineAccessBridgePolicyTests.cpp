#include "DSPKernelBridge.h"
#include "NativeTestAssert.hpp"
#include "DSPToneEQ.h"
#include "DSPPolicyBridge.h"
#include "UpsamplerDSP.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include "DSPAttachCatalogBridge.h"
#include <cstring>

extern "C" {
#include "DACAUHALBridgeVolume.h"
}

namespace sub_DSPLivePipelineAccessBridgePolicyTests {
namespace {
void testLivePipelineAccessRequiresSnapshot() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_live_pipeline_access_requires_snapshot(), 1);
}

void testLivePipelineAccessCheckScript() {
    QUANTAP_NATIVE_EXPECT(
        std::strcmp(quantap_dsp_live_pipeline_access_check_script(),
                    "scripts/check-dsp-pipeline-access.py") == 0);
}

} // namespace

int runDSPLivePipelineAccessBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testLivePipelineAccessRequiresSnapshot();
    testLivePipelineAccessCheckScript();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DSPLivePipelineAccessBridgePolicyTests
