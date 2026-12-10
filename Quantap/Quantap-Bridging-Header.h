/// C ABI domain umbrellas only: import `<Domain>Bridge.h` files, never `.hpp`, Internal headers, or heavy C++ types.
/// Each domain umbrella imports its own `.h` C ABI doors.

#import "Audio/Native/Support/SupportBridge.h"
#import "Audio/Native/DSP/DSPBridge.h"
#import "Audio/Native/Tap/TapBridge.h"
#import "Audio/Native/HAL/HALBridge.h"
#import "Audio/Native/Network/NetworkBridge.h"
#import "Audio/Native/Spectrum/SpectrumBridge.h"
#import "Audio/Native/Grid/GridBridge.h"
#import "Audio/Native/Control/ControlBridge.h"
#import "Audio/Native/SourceToSink/SourceToSinkBridge.h"
#import "Audio/Native/Host/HostBridge.h"
