#pragma once

#include <CoreAudio/AudioHardware.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

enum {
    quantapUSBChainKindBus = 0,
    quantapUSBChainKindHub = 1,
    quantapUSBChainKindDevice = 2,
    quantapUSBChainKindPort = 3
};

enum { quantapUSBChainNameCap = 96,
       quantapUSBChainNodeCap = 32 };

typedef struct QuantapUSBChainNode {
    char name[96];
    int depth;
    int kind;
    int builtIn;
    int isDAC;
    int isHub;
    uint32_t locationID;
} QuantapUSBChainNode;

typedef struct QuantapUSBChainFakeNode {
    const char* name;
    int parentIndex;
    int isBus;
    int isHub;
    int builtIn;
    uint32_t locationID;
    int isPort;
} QuantapUSBChainFakeNode;

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_usb_chain_should_warn(int otherDeviceCount);

int quantap_usb_chain_other_device_count(
    const QuantapUSBChainNode* nodes, int count);

int quantap_usb_chain_same_device(uint32_t locationA, uint32_t locationB);

int quantap_usb_chain_is_hub(const char* className, int deviceClass);

int quantap_usb_chain_is_bus(const char* className);

int quantap_usb_chain_is_port(const char* className);

int quantap_usb_chain_port_label(
    const char* className, const char* _Nullable registryName, char* out, int cap);

int quantap_usb_chain_is_built_in(
    int hasBuiltInProperty,
    const char* className,
    const char* productName,
    uint32_t vendorID);

int quantap_usb_chain_format(
    const QuantapUSBChainNode* nodes, int count, char* out, int cap);

int quantap_usb_chain_format_shared_tooltip(
    const QuantapUSBChainNode* nodes, int count, char* out, int cap);

int quantap_usb_chain_collect_from_fake(
    const QuantapUSBChainFakeNode* nodes,
    int count,
    int dacIndex,
    QuantapUSBChainNode* out,
    int cap,
    int* outCount);

int quantap_usb_chain_walk_registry(
    AudioObjectID device,
    const char* _Nullable uid,
    QuantapUSBChainNode* out,
    int cap,
    int* outCount);
#endif

int quantap_usb_chain_copy_for_device(
    AudioObjectID device,
    const char* _Nullable uid,
    char* chainOut,
    int chainCap,
    char* warnOut,
    int warnCap);

typedef void (*QuantapUSBChainChangedFn)(void* _Nullable ctx);

int quantap_usb_chain_watch_start(
    QuantapUSBChainChangedFn callback, void* _Nullable ctx);

void quantap_usb_chain_watch_stop(void);

#if defined(DEBUG) || defined(QUANTAP_TEST_HOOKS)
void quantap_usb_chain_watch_test_fire(void);
#endif
#if defined(QUANTAP_TEST_HOOKS)
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_usb_chain_watch_test_fail_port(int on);
#endif
#endif

QUANTAP_C_BRIDGE_END
