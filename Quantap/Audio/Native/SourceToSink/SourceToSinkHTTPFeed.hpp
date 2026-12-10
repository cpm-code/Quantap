#pragma once

/// Source→Sink post-process tee into the session pack / HTTP ring.
/// DSP and TAP egress writers call these after a successful ring write.

#ifdef __cplusplus
extern "C" {
#endif

void quantap_source_to_sink_http_feed_from_ring(
    void* ring, const void* data, int length, int bpf, int ceiling);
void quantap_source_to_sink_http_feed_discard_newest(void* ring, int length);

#ifdef __cplusplus
}
#endif
