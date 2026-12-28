#include "DSPParameterPresentationBridge.h"
#include "NativeTestAssert.hpp"

namespace {

void testMenuRejectsJunkAndOverflow() {
    QuantapDSPRemoteRendererMenu menu{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remote_renderer_menu_parse("off", &menu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(menu.isOff, 1);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remote_renderer_menu_parse("4", &menu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(menu.isOff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(menu.modeCode, 4);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remote_renderer_menu_parse("4abc", &menu), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remote_renderer_menu_parse("-4", &menu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(menu.modeCode, 0);
    QUANTAP_NATIVE_EXPECT_EQ(menu.isOff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remote_renderer_menu_parse("4294967296", &menu), 0);
    // Truncating overflow must not land on a valid mode.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_remote_renderer_menu_parse("4294967300", &menu), 0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DSPRemoteRendererMenuPolicyTests) {
    testMenuRejectsJunkAndOverflow();
}
