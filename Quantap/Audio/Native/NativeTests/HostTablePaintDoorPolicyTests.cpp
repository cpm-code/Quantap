#include "HostTablePaintDoor.h"
#include "NativeTestAssert.hpp"

namespace {

void testDepthMenuRejectsJunkNegativesAndOverflow() {
    QuantapRemoteRendererPCMDepthMenu menu{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_depth_menu_parse("24", &menu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(menu.bits, 24);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_depth_menu_parse("24abc", &menu), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_depth_menu_parse("-1", &menu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(menu.bits, 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_remote_renderer_pcm_depth_menu_parse("4294967296", &menu), 0);
}

void testRateMenuRejectsHugeFloatAndJunk() {
    QuantapRemoteRendererPCMRateMenu menu{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_rate_menu_parse("96000", &menu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(menu.hertz, 96000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_rate_menu_parse("96000.4", &menu), 1);
    QUANTAP_NATIVE_EXPECT_EQ(menu.hertz, 96000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_rate_menu_parse("1e20", &menu), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_rate_menu_parse("96000abc", &menu), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_remote_renderer_pcm_rate_menu_parse("-48000", &menu), 0);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(HostTablePaintDoorPolicyTests) {
    testDepthMenuRejectsJunkNegativesAndOverflow();
    testRateMenuRejectsHugeFloatAndJunk();
}
