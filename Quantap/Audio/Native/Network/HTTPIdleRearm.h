#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
/// Unarmed+eligible arms `now+0.35`; due+eligible fires and arms `now+2.5`; ineligible clears `*due`.
int quantap_http_idle_rearm_advance(int eligible, double now, double* _Null_unspecified due, int* _Null_unspecified fire);
#endif

void quantap_http_idle_rearm_note_output(int outputMode, int lanMonitorEnabled, int remoteSelected);
void quantap_http_idle_rearm_note_music(double sampleRate, int bits, int channels, int isFloat);
void quantap_http_idle_rearm_note_bind(int inProgress);
/// Null ring unbinds only if it matches the bound ring.
void quantap_http_idle_rearm_bind_pack(void* _Nullable ring, void* _Nullable meter);
void quantap_http_idle_rearm_unbind_pack(void* _Nullable ring);

double quantap_http_idle_rearm_pcm_cushion_seconds(void);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_http_idle_rearm_http_out_now(void);
int quantap_http_idle_rearm_sink_idle_now(void);
int quantap_http_idle_rearm_local_dac_now(void);
/// 1 when the output router routes audio to the Local DAC (Local DAC mode, or Remote Renderer with monitor enabled).
int quantap_http_idle_rearm_uses_local_dac_now(void);
/// 1 when a remote renderer is selected.
int quantap_http_idle_rearm_remote_renderer_now(void);
/// 1 when a remote renderer is selected and the local DAC monitor is off.
int quantap_http_idle_rearm_remote_without_local_monitor_now(void);
int quantap_http_idle_rearm_needs_now(void);
/// Live slot first, else play-path binding.
void quantap_http_idle_rearm_copy_gate(int32_t* _Null_unspecified phase, int32_t* _Null_unspecified streaming);
int quantap_http_idle_rearm_bind_now(void);
int quantap_http_idle_rearm_pcm_waiting_now(void);
int quantap_http_idle_rearm_route_open(void);
void quantap_http_idle_rearm_reset_facts(void);

void quantap_http_idle_rearm_service(void);
uint64_t quantap_http_idle_rearm_delay_ns(void);

void quantap_pcmhttp_server_register_live(void* _Null_unspecified server);
void quantap_pcmhttp_server_unregister_live(void* _Null_unspecified server);

/// Abort-path rearm: HTTP out, sink not idle, and no live GET or the stream needs a rearm.
void quantap_http_idle_rearm_after_abort(void* _Null_unspecified ctx);
#endif

QUANTAP_EXTERN_C_END
