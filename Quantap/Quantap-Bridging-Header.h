/// C ABI domain umbrellas only: import `<Domain>Bridge.h` files, never `.hpp`, Internal headers, or heavy C++ types.
/// Each domain umbrella imports its own `.h` C ABI bridges.

#include "Audio/Native/Support/SupportBridge.h"
#include "Audio/Native/DSP/DSPBridge.h"
#include "Audio/Native/Tap/TapBridge.h"
#include "Audio/Native/HAL/HALBridge.h"
#include "Audio/Native/Network/NetworkBridge.h"
#include "Audio/Native/Spectrum/SpectrumBridge.h"
#include "Audio/Native/Grid/GridBridge.h"
#include "Audio/Native/Control/ControlBridge.h"
#include "Audio/Native/SourceToSink/SourceToSinkBridge.h"
#include "Audio/Native/Host/HostBridge.h"
#include "Audio/Native/File/FileBridge.h"
