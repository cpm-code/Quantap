#include "USBChainBridge.h"
#include "FixedText.hpp"

#include <cstdio>
#include <cstring>

namespace {

int isCompositeOfDAC(const QuantapUSBChainFakeNode* nodes, int dacIndex, int index) {
    // A root port carries its device's locationID; it is not a composite part.
    if (index == dacIndex || nodes[index].isPort || nodes[index].isBus) {
        return 0;
    }
    return quantap_usb_chain_same_device(nodes[index].locationID, nodes[dacIndex].locationID);
}

int emitTree(
    const QuantapUSBChainFakeNode* nodes,
    int count,
    int dacIndex,
    int index,
    int depth,
    QuantapUSBChainNode* out,
    int cap,
    int* written) {
    if (!nodes || !out || !written || index < 0 || index >= count || *written >= cap) {
        return 0;
    }
    if (!isCompositeOfDAC(nodes, dacIndex, index)) {
        QuantapUSBChainNode& node = out[*written];
        std::memset(&node, 0, sizeof(node));
        copyCStr(node.name, nodes[index].name);
        node.depth = depth;
        node.builtIn = nodes[index].builtIn ? 1 : 0;
        node.isDAC = (index == dacIndex) ? 1 : 0;
        node.isHub = nodes[index].isHub ? 1 : 0;
        node.locationID = nodes[index].locationID;
        if (nodes[index].isBus) {
            node.kind = quantapUSBChainKindBus;
            node.isHub = 0;
        } else if (nodes[index].isPort) {
            node.kind = quantapUSBChainKindPort;
            node.isHub = 0;
        } else if (nodes[index].isHub) {
            node.kind = quantapUSBChainKindHub;
            node.isHub = 1;
        } else {
            node.kind = quantapUSBChainKindDevice;
        }
        ++(*written);
    }
    for (int child = 0; child < count; ++child) {
        if (nodes[child].parentIndex == index) {
            emitTree(nodes, count, dacIndex, child, depth + 1, out, cap, written);
        }
    }
    return 1;
}

int appendText(char* out, int cap, const char* text) {
    if (!out || cap <= 0 || !text) {
        return 0;
    }
    const int used = static_cast<int>(std::strlen(out));
    const int n = static_cast<int>(std::strlen(text));
    if (used + n >= cap) {
        const int room = cap - 1 - used;
        if (room > 0) {
            std::memcpy(out + used, text, static_cast<size_t>(room));
        }
        out[cap - 1] = '\0';
        return 0;
    }
    std::memcpy(out + used, text, static_cast<size_t>(n));
    out[used + n] = '\0';
    return 1;
}

int parentIndexByDepth(const QuantapUSBChainNode* nodes, int index) {
    if (!nodes || index <= 0 || nodes[index].depth <= 0) {
        return -1;
    }
    const int want = nodes[index].depth - 1;
    for (int i = index - 1; i >= 0; --i) {
        if (nodes[i].depth == want) {
            return i;
        }
    }
    return -1;
}

int isRootPort(const QuantapUSBChainNode* nodes, int index) {
    const int parent = parentIndexByDepth(nodes, index);
    return (parent >= 0 && nodes[parent].kind == quantapUSBChainKindBus) ? 1 : 0;
}

int hasHubWord(const char* name) {
    return (std::strstr(name, "Hub") || std::strstr(name, "hub")) ? 1 : 0;
}

// Controller, root port and every hub get a kind word; hub ports are skipped.
int appendNodeLabel(const QuantapUSBChainNode* nodes, int i, int hops, char* out, int cap) {
    const QuantapUSBChainNode& node = nodes[i];
    if (node.kind == quantapUSBChainKindPort && !isRootPort(nodes, i)) {
        return 1;
    }
    if (hops > 0 && !appendText(out, cap, " \xe2\x86\x92 ")) {
        return 0;
    }
    const char* name = node.name[0] ? node.name : "USB device";
    const char* prefix = "";
    if (node.kind == quantapUSBChainKindBus) {
        prefix = "controller ";
    } else if (node.kind == quantapUSBChainKindPort) {
        prefix = "port ";
    } else if ((node.isHub || node.kind == quantapUSBChainKindHub) && !hasHubWord(name)) {
        prefix = "hub ";
    }
    if (!appendText(out, cap, prefix) || !appendText(out, cap, name)) {
        return 0;
    }
    const int tagInternal = node.builtIn && !node.isDAC && node.kind != quantapUSBChainKindBus &&
                            node.kind != quantapUSBChainKindPort;
    if (tagInternal && !appendText(out, cap, " (internal)")) {
        return 0;
    }
    return 1;
}

int isOtherSharedDevice(const QuantapUSBChainNode& node) {
    if (node.isDAC) {
        return 0;
    }
    if (node.kind != quantapUSBChainKindDevice || node.isHub) {
        return 0;
    }
    if (node.builtIn) {
        return 0;
    }
    return 1;
}

int appendSharedNames(
    const QuantapUSBChainNode* nodes, int count, char* out, int cap, int nameLimit, int withPlus) {
    if (!nodes || count <= 0) {
        return 1;
    }
    int total = 0;
    int shown = 0;
    for (int i = 0; i < count; ++i) {
        if (!isOtherSharedDevice(nodes[i])) {
            continue;
        }
        ++total;
        if (nameLimit > 0 && shown >= nameLimit) {
            continue;
        }
        if (shown > 0 && !appendText(out, cap, ", ")) {
            return 0;
        }
        const char* name = nodes[i].name[0] ? nodes[i].name : "USB device";
        if (!appendText(out, cap, name)) {
            return 0;
        }
        ++shown;
    }
    if (withPlus && nameLimit > 0 && total > nameLimit) {
        char plus[24];
        std::snprintf(plus, sizeof(plus), ", +%d", total - nameLimit);
        if (!appendText(out, cap, plus)) {
            return 0;
        }
    }
    return 1;
}

} // namespace

int quantap_usb_chain_should_warn(int otherDeviceCount) {
    return otherDeviceCount > 0 ? 1 : 0;
}

int quantap_usb_chain_other_device_count(const QuantapUSBChainNode* nodes, int count) {
    if (!nodes || count <= 0) {
        return 0;
    }
    int others = 0;
    for (int i = 0; i < count; ++i) {
        if (isOtherSharedDevice(nodes[i])) {
            ++others;
        }
    }
    return others;
}

int quantap_usb_chain_same_device(uint32_t locationA, uint32_t locationB) {
    return (locationA != 0 && locationA == locationB) ? 1 : 0;
}

int quantap_usb_chain_format(const QuantapUSBChainNode* nodes, int count, char* out, int cap) {
    if (!out || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (!nodes || count <= 0) {
        return 0;
    }
    int dac = -1;
    for (int i = 0; i < count; ++i) {
        if (nodes[i].isDAC) {
            dac = i;
            break;
        }
    }
    if (dac < 0) {
        dac = count - 1;
    }

    int path[quantapUSBChainNodeCap];
    int pathLen = 0;
    int index = dac;
    while (index >= 0 && pathLen < quantapUSBChainNodeCap) {
        path[pathLen++] = index;
        index = parentIndexByDepth(nodes, index);
    }

    if (!appendText(out, cap, "USB path: ")) {
        return static_cast<int>(std::strlen(out));
    }
    const int root = path[pathLen - 1];
    const int startWithMac = nodes[root].builtIn || nodes[root].kind != quantapUSBChainKindBus;
    int hops = 0;
    if (startWithMac) {
        if (!appendText(out, cap, "Mac")) {
            return static_cast<int>(std::strlen(out));
        }
        hops = 1;
    }
    for (int p = pathLen - 1; p >= 0; --p) {
        const int i = path[p];
        if (!appendNodeLabel(nodes, i, hops, out, cap)) {
            return static_cast<int>(std::strlen(out));
        }
        if (nodes[i].kind != quantapUSBChainKindPort || isRootPort(nodes, i)) {
            ++hops;
        }
    }
    if (quantap_usb_chain_other_device_count(nodes, count) > 0) {
        if (!appendText(out, cap, "  \xe2\x9a\xa0 shared: ")) {
            return static_cast<int>(std::strlen(out));
        }
        if (!appendSharedNames(nodes, count, out, cap, 2, 1)) {
            return static_cast<int>(std::strlen(out));
        }
    }
    return static_cast<int>(std::strlen(out));
}

int quantap_usb_chain_format_shared_tooltip(const QuantapUSBChainNode* nodes, int count, char* out, int cap) {
    if (!out || cap <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (!appendSharedNames(nodes, count, out, cap, 0, 0)) {
        return static_cast<int>(std::strlen(out));
    }
    return static_cast<int>(std::strlen(out));
}

int quantap_usb_chain_collect_from_fake(
    const QuantapUSBChainFakeNode* nodes,
    int count,
    int dacIndex,
    QuantapUSBChainNode* out,
    int cap,
    int* outCount) {
    if (outCount) {
        *outCount = 0;
    }
    if (!nodes || count <= 0 || !out || cap <= 0 || dacIndex < 0 || dacIndex >= count) {
        return 0;
    }
    int root = dacIndex;
    int guard = 0;
    while (nodes[root].parentIndex >= 0 && nodes[root].parentIndex < count && guard < count + 2) {
        root = nodes[root].parentIndex;
        ++guard;
    }
    int written = 0;
    emitTree(nodes, count, dacIndex, root, 0, out, cap, &written);
    if (outCount) {
        *outCount = written;
    }
    return written > 0 ? 1 : 0;
}

int quantap_usb_chain_copy_for_device(
    AudioObjectID device,
    const char* uid,
    char* chainOut,
    int chainCap,
    char* warnOut,
    int warnCap) {
    if (chainOut && chainCap > 0) {
        chainOut[0] = '\0';
    }
    if (warnOut && warnCap > 0) {
        warnOut[0] = '\0';
    }
    QuantapUSBChainNode nodes[quantapUSBChainNodeCap];
    int count = 0;
    if (!quantap_usb_chain_walk_registry(device, uid, nodes, quantapUSBChainNodeCap, &count) || count <= 0) {
        return 0;
    }
    quantap_usb_chain_format(nodes, count, chainOut, chainCap);
    quantap_usb_chain_format_shared_tooltip(nodes, count, warnOut, warnCap);
    return 1;
}
