#include "NativeTestAssert.hpp"
#include "USBChainBridge.h"

#include <cstring>
#include "USBChainBridgePolicyTestsSupport.hpp"

namespace {
using namespace USBChainBridgePolicyTestsSupport;

QuantapUSBChainFakeNode makePort(const char* name, int parent, uint32_t location) {
    QuantapUSBChainFakeNode node = makeNode(name, parent, 0, 0, 1, location);
    node.isPort = 1;
    return node;
}

void testSiblingOnOtherRootPortWarns() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("USB3.1 Hub", 0, 0, 1, 1, 0x00140000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x00140010),
        makeNode("iPhone", 0, 0, 0, 0, 0x00180000),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 4, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 1);
    char text[256];
    char tip[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → USB3.1 Hub (internal) → FiiO KA3  ⚠ shared: iPhone") == 0);
    quantap_usb_chain_format_shared_tooltip(nodes, count, tip, sizeof(tip));
    QUANTAP_NATIVE_EXPECT(std::strcmp(tip, "iPhone") == 0);
}

void testThreeSharedTruncates() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("USB3.1 Hub", 0, 0, 1, 1, 0x00140000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x00140010),
        makeNode("Magic Keyboard", 1, 0, 0, 0, 0x00140020),
        makeNode("USB SSD", 1, 0, 0, 0, 0x00140030),
        makeNode("Webcam", 1, 0, 0, 0, 0x00140040),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 6, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 3);
    char text[256];
    char tip[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → USB3.1 Hub (internal) → FiiO KA3  ⚠ shared: Magic Keyboard, USB SSD, +1") == 0);
    quantap_usb_chain_format_shared_tooltip(nodes, count, tip, sizeof(tip));
    QUANTAP_NATIVE_EXPECT(std::strcmp(tip, "Magic Keyboard, USB SSD, Webcam") == 0);
}

void testBareDACHasPathLabel() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("FiiO KA3", -1, 0, 0, 0, 0x00140010),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 1, 0, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(count, 1);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[0].isDAC, 1);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → FiiO KA3") == 0);
}

void testBusAndDACPathUsesMac() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x00100000),
        makeNode("FiiO KA3", 0, 0, 0, 0, 0x00100010),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 2, 1, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(count, 2);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → FiiO KA3") == 0);
}

void testPortClassifiers() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_port("AppleUSB20XHCIARMPort"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_port("AppleT8103USB30XHCIPort"), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_port("AppleUSB20HubPort"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_port("IOThunderboltPort"), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_is_port("AppleT6000USBXHCI"), 0);
    char label[96];
    quantap_usb_chain_port_label("AppleUSB20XHCIARMPort", "usb-drd1-port-hs", label, sizeof(label));
    QUANTAP_NATIVE_EXPECT(std::strcmp(label, "usb-drd1-port-hs (USB 2.0)") == 0);
    quantap_usb_chain_port_label("AppleUSB30XHCIARMPort", "usb-drd0-port-ss", label, sizeof(label));
    QUANTAP_NATIVE_EXPECT(std::strcmp(label, "usb-drd0-port-ss (USB 3)") == 0);
}

void testAppleSiliconRootPortShowsControllerAndPort() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x01000000),
        makePort("usb-drd1-port-hs (USB 2.0)", 0, 0x01100000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x01100000),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 3, 2, nodes, &count), 1);
    QUANTAP_NATIVE_EXPECT_EQ(count, 3);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[1].kind, quantapUSBChainKindPort);
    QUANTAP_NATIVE_EXPECT_EQ(nodes[2].isDAC, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_other_device_count(nodes, count), 0);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → port usb-drd1-port-hs (USB 2.0) → FiiO KA3") == 0);
}

void testHubsLabeledAndHubPortsSkipped() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x01000000),
        makePort("usb-drd1-port-ss (USB 3)", 0, 0x01200000),
        makeNode("USB3.1 Hub", 1, 0, 1, 0, 0x01200000),
        makePort("Port1 (USB 3)", 2, 0x01210000),
        makeNode("Anker 4-Port", 3, 0, 1, 0, 0x01210000),
        makeNode("FiiO KA3", 4, 0, 0, 0, 0x01214000),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 6, 5, nodes, &count), 1);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → port usb-drd1-port-ss (USB 3) → USB3.1 Hub → hub Anker 4-Port → FiiO KA3") == 0);
}

void testOtherDeviceOnSameControllerWarns() {
    const QuantapUSBChainFakeNode fake[] = {
        makeNode("AppleT6000USBXHCI", -1, 1, 0, 1, 0x01000000),
        makePort("usb-drd1-port-hs (USB 2.0)", 0, 0x01100000),
        makeNode("FiiO KA3", 1, 0, 0, 0, 0x01100000),
        makeNode("USB SSD", 0, 0, 0, 0, 0x01200000),
    };
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    QUANTAP_NATIVE_EXPECT_EQ(collect(fake, 4, 2, nodes, &count), 1);
    char text[256];
    quantap_usb_chain_format(nodes, count, text, sizeof(text));
    QUANTAP_NATIVE_EXPECT(std::strcmp(text, "USB path: Mac → controller AppleT6000USBXHCI → port usb-drd1-port-hs (USB 2.0) → FiiO KA3  ⚠ shared: USB SSD") == 0);
}

void testEmptyDeviceIsQuiet() {
    char chain[32];
    char warn[32];
    std::memset(chain, 0x5a, sizeof(chain));
    std::memset(warn, 0x5a, sizeof(warn));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_chain_copy_for_device(0, "", chain, 32, warn, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(chain[0], '\0');
    QUANTAP_NATIVE_EXPECT_EQ(warn[0], '\0');
}

} // namespace

int runUSBChainPathPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testSiblingOnOtherRootPortWarns();
    testThreeSharedTruncates();
    testBareDACHasPathLabel();
    testBusAndDACPathUsesMac();
    testPortClassifiers();
    testAppleSiliconRootPortShowsControllerAndPort();
    testHubsLabeledAndHubPortsSkipped();
    testOtherDeviceOnSameControllerWarns();
    testEmptyDeviceIsQuiet();
    return quantap::native_test::failureCount() - start;
}
