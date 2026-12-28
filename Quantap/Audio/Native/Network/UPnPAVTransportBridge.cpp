#include "UPnPBridge.h"

#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "FixedText.hpp"
#include "HTTPFetchBridge.h"
#include "TextOps.hpp"
#include "UnfairLock.hpp"
#include "UPnPControlBridge.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>

struct QuantapAVTransport {
    mutable quantap::support::UnfairLock lock;
    char control[512]{};
    char stream[768]{};
    double rate = kPCMMinRate;
    int bits = 16;
    int channels = 2;
    int wav = 1;
};

namespace {

int formatFits(const FixedTextResult& wrote) {
    return wrote.truncated ? 0 : 1;
}

int postAV(const char* controlURL, int action, const char* streamURL, const char* didl) {
    QuantapHTTPFetchResult out{};
    quantap_upnp_av_invoke(controlURL, action, streamURL, didl, quantap_upnp_soap_default_timeout(), &out);
    const int fault = (out.body != nullptr && out.bodyLen > 0)
                          ? quantap_upnp_soap_body_is_fault(
                                reinterpret_cast<const char*>(out.body), out.bodyLen)
                          : 0;
    const int ok = (out.error == 0 && out.status > 0 && out.status < 400 && fault == 0) ? 1 : 0;
    std::free(out.body);
    return ok;
}

} // namespace

extern "C" {

QuantapAVTransport* quantap_av_transport_create(void) {
    return std::unique_ptr<QuantapAVTransport>(new (std::nothrow) QuantapAVTransport()).release();
}

void quantap_av_transport_destroy(QuantapAVTransport* av) {
    auto owned = std::unique_ptr<QuantapAVTransport>(av);
}

int quantap_av_transport_media_shape(
    const QuantapAVTransport* av, double* rate, int* bits, int* channels, int* wavBody) {
    if (av == nullptr) return 0;
    std::lock_guard<quantap::support::UnfairLock> guard(av->lock);
    if (!(av->rate >= quantap_pcm_min_rate())) return 0;
    if (rate != nullptr) *rate = av->rate;
    if (bits != nullptr) *bits = av->bits;
    if (channels != nullptr) *channels = av->channels;
    if (wavBody != nullptr) *wavBody = av->wav;
    return 1;
}

void quantap_av_transport_note(
    QuantapAVTransport* av,
    const char* controlURL,
    const char* streamURL,
    double rate,
    int bits,
    int channels,
    int wavBody) {
    if (av == nullptr) return;
    // A URL that does not fit is not shortened into a SOAP body, and must not wipe the last good pair.
    if (controlURL != nullptr && std::strlen(controlURL) >= sizeof av->control) return;
    if (streamURL != nullptr && std::strlen(streamURL) >= sizeof av->stream) return;
    std::lock_guard<quantap::support::UnfairLock> guard(av->lock);
    av->control[0] = 0;
    av->stream[0] = 0;
    if (controlURL != nullptr) copyCStr(av->control, sizeof av->control, controlURL);
    if (streamURL != nullptr) copyCStr(av->stream, sizeof av->stream, streamURL);
    if (rate >= quantap_pcm_min_rate()) av->rate = rate;
    if (bits > 0) av->bits = bits;
    if (channels > 0) av->channels = channels;
    av->wav = wavBody != 0 ? 1 : 0;
}

int quantap_av_transport_stop(const QuantapAVTransport* av) {
    if (av == nullptr) return 0;
    char control[sizeof av->control]{};
    {
        std::lock_guard<quantap::support::UnfairLock> guard(av->lock);
        if (av->control[0] == 0) return 0;
        copyCStr(control, sizeof control, av->control);
    }
    return postAV(control, quantapSOAPActionStop, "", "");
}

int quantap_av_transport_post(const QuantapAVTransport* av, int play) {
    if (av == nullptr) return 0;
    char control[sizeof av->control]{};
    char stream[sizeof av->stream]{};
    double rate = kPCMMinRate;
    int bits = 16;
    int channels = 2;
    int wav = 1;
    {
        std::lock_guard<quantap::support::UnfairLock> guard(av->lock);
        if (av->control[0] == 0 || av->stream[0] == 0) return 0;
        copyCStr(control, sizeof control, av->control);
        copyCStr(stream, sizeof stream, av->stream);
        rate = av->rate;
        bits = av->bits;
        channels = av->channels;
        wav = av->wav;
    }
    if (play != 0) return postAV(control, quantapSOAPActionPlay, "", "");
    const std::string escaped = quantap::textOps::escapeXML(stream);
    char proto[192];
    if (wav != 0) {
        copyCStr(proto, sizeof proto, "http-get:*:audio/wav:DLNA.ORG_PN=WAV;DLNA.ORG_OP=00");
    } else {
        // LPCM protocolInfo is a fixed sentence. An unbounded rate (inf, or a
        // value that will not fit the sentence) must not be posted as a cut-off URI.
        if (!std::isfinite(rate) || rate > kPCMRate192000 * 64.0) return 0;
        if (formatFits(formatInto(
                proto,
                "http-get:*:audio/L{};rate={:.0f};channels={}:DLNA.ORG_PN=LPCM;DLNA.ORG_OP=00",
                bits,
                rate,
                channels)) == 0) {
            return 0;
        }
    }
    char didl[1600];
    if (formatFits(formatInto(
            didl,
            "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
            "<item id=\"1\" parentID=\"0\" restricted=\"1\"><dc:title>Quantap</dc:title>"
            "<upnp:class>object.item.audioItem.audioBroadcast</upnp:class>"
            "<res protocolInfo=\"{}\">{}</res></item></DIDL-Lite>",
            proto,
            escaped.c_str())) == 0) {
        return 0;
    }
    return postAV(control, quantapSOAPActionSetAVTransportURI, stream, didl);
}

} // extern "C"
