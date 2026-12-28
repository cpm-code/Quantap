#include "NativeTestAssert.hpp"
#include "USBChainBridge.h"

#include <cstring>
#include "USBChainBridgePolicyTestsSupport.hpp"

namespace {
using namespace USBChainBridgePolicyTestsSupport;

void testWarnPolicy() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_should_warn(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_should_warn(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_should_warn(3), 1);
}

void testSameDeviceAndClassifiers() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_same_device(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_same_device(0x00140000, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_same_device(0x00140000, 0x00140000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_same_device(0x00140000, 0x00180000), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_hub("AppleUSB30Hub", 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_hub("IOUSBHostDevice", 9), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_hub("IOUSBHostDevice", 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_hub("AppleT6000USBXHCI", 9), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_bus("AppleT6000USBXHCI"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_bus("AppleUSBVHCIBCE"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_bus("AppleUSB20InternalHub"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_bus("IOUSBHostDevice"), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_is_built_in(1, "IOUSBHostDevice", "Some Disk", 0x0781), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_is_built_in(0, "AppleUSB20InternalHub", "USB2.0 Hub", 0x05ac), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_is_built_in(0, "AppleT6000USBXHCI", "AppleT6000USBXHCI", 0x05ac), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_is_built_in(0, "IOUSBHostDevice", "FaceTime HD Camera", 0x05ac), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_is_built_in(0, "IOUSBHostDevice", "FiiO KA3", 0x2972), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_is_built_in(0, "IOUSBHostDevice", "USB3.1 Hub", 0x05ac), 0);

    // Apple Silicon ports contain "XHCI" but are not the host controller.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_bus("AppleUSB20XHCIARMPort"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_hub("AppleUSB20XHCIARMPort", 9), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_bus("AppleT8103USB30XHCIPort"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_hub("AppleT8103USB30XHCIPort", 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_bus("AppleUSB20XHCIARMHub"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_hub("AppleUSB20XHCIARMHub", 9), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_is_built_in(0, "AppleUSB20XHCIARMHub", "USB3.1 Hub", 0x05ac), 1);
}

void testQuietBuiltInHubNoWarn() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("USB3.1 Hub", 0, 0, 1, 1, 0x00140000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x00140010),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 3, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(count, 3);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[0].kind, quantapUSBChainKindBus);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[0].builtIn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[1].isHub, 1);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[1].builtIn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[2].isDAC, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_should_warn(0), 0);
    char text[256];
    char tip[256];
    std::memset(tip, 0x5a, sizeof(tip));
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → USB3.1 Hub (internal) → FiiO KA3") == 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(text, "shared:") == nullptr);
    quantap_usb_chain_format_shared_tooltip(nodes, count, tip, sizeof(tip));
    QUANTAP_NATIVE_EXPECT_EQ(tip[0], '\0');
}

void testBuiltInSiblingDoesNotWarn() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("USB3.1 Hub", 0, 0, 1, 1, 0x00140000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x00140010),
        makeNode("FaceTime HD Camera", 1, 0, 0, 1, 0x00140020),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 4, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(count, 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 0);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → USB3.1 Hub (internal) → FiiO KA3") == 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(text, "FaceTime") == nullptr);
}

void testExternalDiskWarns() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("USB3.1 Hub", 0, 0, 1, 1, 0x00140000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x00140010),
        makeNode("SanDisk Ultra", 1, 0, 0, 0, 0x00140030),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 4, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_chain_should_warn(quantap_usb_chain_other_device_count(nodes, count)), 1);
    char text[256];
    char tip[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → USB3.1 Hub (internal) → FiiO KA3  ⚠ shared: SanDisk Ultra") == 0);
    quantap_usb_chain_format_shared_tooltip(nodes, count, tip, sizeof(tip));
    QUANTAP_NATIVE_EXPECT(std::strcmp(tip, "SanDisk Ultra") == 0);
}

void testCompositeHIDIsNotASibling() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("USB3.1 Hub", 0, 0, 1, 1, 0x00140000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x00140010),
        makeNode("FiiO KA3 HID", 1, 0, 0, 0, 0x00140010),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 4, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(count, 3);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 0);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → USB3.1 Hub (internal) → FiiO KA3") == 0);
    QUANTAP_NATIVE_EXPECT(std::strstr(text, "HID") == nullptr);
}

void testEmptyExternalHubNoWarn() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("USB3.0 Hub", 0, 0, 1, 0, 0x00180000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x00180010),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 3, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(count, 3);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[1].isHub, 1);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[1].builtIn, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 0);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → USB3.0 Hub → FiiO KA3") == 0);
}

// M1 Max: AppleT6000USBXHCI@01000000 -> usb-drd1-port-hs (AppleUSB20XHCIARMPort) -> FiiO KA3.

// Hub ports under a hub are not shown; each hub is labelled.

// Anything else on the same controller warns, even on another root port.

} // namespace

int runUSBChainPathPolicyTests();

QUANTAP_NATIVE_TEST(USBChainBridgePolicyTests) {
    const int before = quantap::native_test::failureCount();
    testWarnPolicy();
    testSameDeviceAndClassifiers();
    testQuietBuiltInHubNoWarn();
    testBuiltInSiblingDoesNotWarn();
    testExternalDiskWarns();
    testCompositeHIDIsNotASibling();
    testEmptyExternalHubNoWarn();
    if (runUSBChainPathPolicyTests() != 0) return 1;
    return quantap::native_test::failureCount() - before;
}
