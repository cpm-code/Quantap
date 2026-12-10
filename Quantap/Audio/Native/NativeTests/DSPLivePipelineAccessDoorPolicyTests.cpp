#include "DSPKernelDoor.h"
#include "NativeTestAssert.hpp"
#include "DSPToneEQ.h"
#include "DSPPolicyDoor.h"
#include "UpsamplerDSP.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include "DSPAttachCatalogDoor.h"
#include <cstring>

extern "C" {
#include "DACAUHALDoorVolume.h"
}

namespace sub_DSPLivePipelineAccessDoorPolicyTests {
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

int runDSPLivePipelineAccessDoorPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testLivePipelineAccessRequiresSnapshot();
    testLivePipelineAccessCheckScript();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_DSPLivePipelineAccessDoorPolicyTests
