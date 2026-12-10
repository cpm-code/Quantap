#include "UPnPDoor.h"

#include "AudioDeadlinePolicy.h"
#include "HTTPFetchDoor.h"
#include "HTTPWireDoor.h"
#include "FixedText.hpp"
#include "TextOps.hpp"

#include <dispatch/dispatch.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include "AudioDeadlineShared.h"

struct QuantapAVTransport {
    char control[512]{};
    char stream[768]{};
    double rate = kPCMMinRate;
    int bits = 16;
    int channels = 2;
    int wav = 1;
};

namespace {

/// One in-flight SOAP POST. The callback and the waiter share ownership;
/// the last shared_ptr drop frees the semaphore.
struct AVWait {
    std::shared_ptr<AVWait> self;
    int status = -1;
    dispatch_semaphore_t sem = nullptr;

    ~AVWait() {
        if (sem != nullptr) {
            dispatch_release(sem);
        }
    }
};

int formatFits(const FixedTextResult& wrote) {
    return wrote.truncated ? 0 : 1;
}

} // namespace

extern "C" {

QuantapAVTransport* quantap_av_transport_create(void) {
    return std::unique_ptr<QuantapAVTransport>(new (std::nothrow) QuantapAVTransport()).release();
}

void quantap_av_transport_destroy(QuantapAVTransport* av) {
    auto owned = std::unique_ptr<QuantapAVTransport>(av);
}

void quantap_av_soap_done(
    int32_t httpStatus, const uint8_t*, int32_t, int32_t error, void* ctx) {
    auto* raw = static_cast<AVWait*>(ctx);
    if (raw == nullptr) return;
    std::shared_ptr<AVWait> wait = std::move(raw->self);
    raw->status = (error != 0 || httpStatus >= 400 || httpStatus <= 0) ? -1 : httpStatus;
    if (raw->sem != nullptr) dispatch_semaphore_signal(raw->sem);
}

int quantap_av_transport_media_shape(
    const QuantapAVTransport* av, double* rate, int* bits, int* channels, int* wavBody) {
    if (av == nullptr || !(av->rate >= quantap_pcm_min_rate())) return 0;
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
    av->control[0] = 0;
    av->stream[0] = 0;
    // A URL that does not fit is not shortened into a SOAP body.
    if (controlURL != nullptr && std::strlen(controlURL) >= sizeof av->control) return;
    if (streamURL != nullptr && std::strlen(streamURL) >= sizeof av->stream) return;
    if (controlURL != nullptr) copyCStr(av->control, sizeof av->control, controlURL);
    if (streamURL != nullptr) copyCStr(av->stream, sizeof av->stream, streamURL);
    if (rate >= quantap_pcm_min_rate()) av->rate = rate;
    if (bits > 0) av->bits = bits;
    if (channels > 0) av->channels = channels;
    av->wav = wavBody != 0 ? 1 : 0;
}

static int postSOAP(const QuantapAVTransport* av, const char* action, const char* inner) {
    if (av == nullptr || av->control[0] == 0 || action == nullptr || inner == nullptr) return 0;
    char envelope[4096];
    if (formatFits(formatInto(
            envelope,
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
            "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
            "<s:Body><u:{} xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">{}</u:{}></s:Body>"
            "</s:Envelope>",
            action,
            inner,
            action)) == 0) {
        return 0;
    }
    char headers[320];
    if (formatFits(formatInto(
            headers,
            "Content-Type: text/xml; charset=\"utf-8\"\r\n"
            "SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#{}\"\r\n",
            action)) == 0) {
        return 0;
    }
    auto wait = std::make_shared<AVWait>();
    wait->sem = dispatch_semaphore_create(0);
    if (wait->sem == nullptr) return 0;
    wait->self = wait;
    quantap_http_fetch_post(
        av->control,
        headers,
        reinterpret_cast<const uint8_t*>(envelope),
        static_cast<int32_t>(std::strlen(envelope)),
        quantap_upnp_soap_default_timeout(),
        quantap_http_read_max_body_bytes(),
        1,
        dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
        quantap_av_soap_done,
        wait.get());
    const int64_t waitNs = static_cast<int64_t>(quantap_upnp_soap_default_timeout() * 1e9) + 500000000LL;
    if (dispatch_semaphore_wait(wait->sem, dispatch_time(DISPATCH_TIME_NOW, waitNs)) != 0) {
        return 0;
    }
    return wait->status > 0 ? 1 : 0;
}

int quantap_av_transport_post(const QuantapAVTransport* av, int play) {
    if (av == nullptr || av->control[0] == 0 || av->stream[0] == 0) return 0;
    if (play != 0) return postSOAP(av, "Play", "<InstanceID>0</InstanceID><Speed>1</Speed>");
    char escaped[1024];
    const int need = quantap_upnp_xml_escape(
        av->stream, static_cast<int>(std::strlen(av->stream)), escaped, static_cast<int>(sizeof escaped));
    if (need <= 0 || need >= static_cast<int>(sizeof escaped)) return 0;
    char proto[192];
    if (av->wav != 0) {
        copyCStr(proto, sizeof proto, "http-get:*:audio/wav:DLNA.ORG_PN=WAV;DLNA.ORG_OP=00");
    } else {
        // LPCM protocolInfo is a fixed sentence. An unbounded rate (inf, or a
        // value that will not fit the sentence) must not be posted as a cut-off URI.
        if (!std::isfinite(av->rate) || av->rate > kPCMRate192000 * 64.0) return 0;
        if (formatFits(formatInto(
                proto,
                "http-get:*:audio/L{};rate={:.0f};channels={}:DLNA.ORG_PN=LPCM;DLNA.ORG_OP=00",
                av->bits,
                av->rate,
                av->channels)) == 0) {
            return 0;
        }
    }
    char didl[1600];
    if (formatFits(formatInto(
            didl,
            "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">"
            "<item id=\"0\" parentID=\"-1\" restricted=\"1\"><dc:title>Quantap</dc:title>"
            "<upnp:class>object.item.audioItem.audioBroadcast</upnp:class>"
            "<res protocolInfo=\"{}\">{}</res></item></DIDL-Lite>",
            proto,
            escaped)) == 0) {
        return 0;
    }
    char didlEsc[2048];
    const int didlNeed = quantap_upnp_xml_escape(
        didl, static_cast<int>(std::strlen(didl)), didlEsc, static_cast<int>(sizeof didlEsc));
    if (didlNeed <= 0 || didlNeed >= static_cast<int>(sizeof didlEsc)) return 0;
    char inner[3200];
    if (formatFits(formatInto(
            inner,
            "<InstanceID>0</InstanceID><CurrentURI>{}</CurrentURI><CurrentURIMetaData>{}</CurrentURIMetaData>",
            escaped,
            didlEsc)) == 0) {
        return 0;
    }
    return postSOAP(av, "SetAVTransportURI", inner);
}

} // extern "C"
