#pragma once

#include "TextOps.hpp"
#include "UPnPBridge.h"

#include <cctype>
#include <cstring>
#include <string>

namespace quantap::upnp {

inline constexpr const char kSOAPEnvelopeOpen[] =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
    "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">\n"
    "  <s:Body>\n";
inline constexpr const char kSOAPEnvelopeClose[] = "  </s:Body>\n</s:Envelope>";

inline std::string xmlElementRaw(const std::string& xml, const char* tag, bool* found = nullptr) {
    const int len = static_cast<int>(xml.size());
    const int need = quantap_upnp_xml_element(xml.c_str(), len, tag, nullptr, 0);
    if (need < 0) {
        if (found) *found = false;
        return {};
    }
    if (found) *found = true;
    std::string raw(static_cast<size_t>(need) + 1, '\0');
    quantap_upnp_xml_element(xml.c_str(), len, tag, raw.data(), need + 1);
    raw.resize(std::strlen(raw.c_str()));
    return raw;
}

inline std::string xmlElementUnescapedTrimmed(
    const std::string& xml, const char* tag, bool* found = nullptr) {
    bool ok = false;
    const std::string raw = xmlElementRaw(xml, tag, &ok);
    if (found) *found = ok;
    if (!ok) return {};
    const int uneed = quantap_upnp_xml_unescape(raw.c_str(), static_cast<int>(raw.size()), nullptr, 0);
    std::string plain;
    if (uneed > 1) {
        plain.assign(static_cast<size_t>(uneed), '\0');
        quantap_upnp_xml_unescape(raw.c_str(), static_cast<int>(raw.size()), plain.data(), uneed);
        plain.resize(std::strlen(plain.c_str()));
    }
    return std::string(quantap::textOps::trim(plain, [](unsigned char c) { return std::isspace(c) != 0; }));
}

} // namespace quantap::upnp
