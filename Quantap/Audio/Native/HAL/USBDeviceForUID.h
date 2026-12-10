#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

int quantap_usb_uid_parse(const char* uid, char* product, int productCap, char* serial, int serialCap);

int quantap_usb_model_parse(const char* modelUID, int* vendorID, int* productID);

/// Find IOUSBHostDevice for CoreAudio USB device when no IOAudioEngine exists; caller releases.
uint32_t quantap_usb_device_for_audio_device(uint32_t audioDevice, const char* uid);

QUANTAP_EXTERN_C_END
