#pragma once

#include "NativeTestAssert.hpp"
#include "USBChainBridge.h"

#include <cstring>

namespace USBChainBridgePolicyTestsSupport {

inline QuantapUSBChainFakeNode makeNode(
    const char* name, int parent, int isBus, int isHub, int builtIn, uint32_t location) {
    QuantapUSBChainFakeNode node;
    std::memset(&node, 0, sizeof(node));
    node.name = name;
    node.parentIndex = parent;
    node.isBus = isBus;
    node.isHub = isHub;
    node.builtIn = builtIn;
    node.locationID = location;
    return node;
}

inline int collect(
    const QuantapUSBChainFakeNode* fake,
    int count,
    int dacIndex,
    QuantapUSBChainNode* out,
    int* outCount) {
    return quantap_usb_chain_collect_from_fake(
        fake, count, dacIndex, out, quantapUSBChainNodeCap, outCount);
}

} // namespace USBChainBridgePolicyTestsSupport
