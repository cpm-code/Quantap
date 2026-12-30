#include "UPnPBridge.h"
#include "QuantapPCMWord.hpp"
#include "TextOps.hpp"
#include "UPnPXMLInternal.hpp"
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string_view>
#include "FixedText.hpp"
#include <string>
#include <vector>

namespace {

using quantap::textOps::asciiIeq;
using quantap::textOps::foldLower;
using quantap::textOps::isAsciiWs;
using quantap::textOps::trim;

constexpr int kMaxCloseName = 128;
constexpr int kMaxXMLDepth = 64;

bool isTagNameChar(char c) {
    return c != '>' && c != '/' && c != '<' && !std::isspace(static_cast<unsigned char>(c));
}

int findLiteral(const char* s, int len, int from, const char* needle, int needleLen) {
    for (int i = from; i + needleLen <= len; ++i) {
        if (std::memcmp(s + i, needle, static_cast<size_t>(needleLen)) == 0) return i;
    }
    return -1;
}

int scanStartTagEnd(const char* xml, int xmlLen, int pos, bool* selfClosing) {
    *selfClosing = false;
    char quote = 0;
    for (int i = pos; i < xmlLen; ++i) {
        const char c = xml[i];
        if (quote != 0) {
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            continue;
        }
        if (c == '>') {
            *selfClosing = (i > pos && xml[i - 1] == '/');
            return i;
        }
    }
    return -1;
}

int readLocalName(const char* xml, int xmlLen, int start, int* endPos, const char** localPtr, int* localLen, bool* overlong) {
    int p = start;
    int bareStart = start;
    *overlong = false;
    while (p < xmlLen && isTagNameChar(xml[p])) {
        if (p - start >= kMaxCloseName) *overlong = true;
        if (xml[p] == ':') bareStart = p + 1;
        ++p;
    }
    *endPos = p;
    *localPtr = xml + bareStart;
    *localLen = p - bareStart;
    return p - start;
}

int copyElementBody(const char* body, int bodyLen, char* out, int outCap) {
    const std::string_view raw = trim(std::string_view(body, static_cast<size_t>(bodyLen)), isAsciiWs);
    if (raw.find("<![CDATA[") == std::string_view::npos) {
        return copyBytesNeed(raw.data(), static_cast<int>(raw.size()), out, outCap);
    }
    std::string unwrapped;
    unwrapped.reserve(raw.size());
    size_t i = 0;
    while (i < raw.size()) {
        if (raw.compare(i, 9, "<![CDATA[") == 0) {
            const size_t end = raw.find("]]>", i + 9);
            if (end == std::string_view::npos) return -1;
            unwrapped.append(raw.data() + i + 9, end - (i + 9));
            i = end + 3;
        } else {
            unwrapped.push_back(raw[i++]);
        }
    }
    const std::string_view trimmed = trim(unwrapped, isAsciiWs);
    return copyBytesNeed(trimmed.data(), static_cast<int>(trimmed.size()), out, outCap);
}

} // namespace

extern "C" {

struct XMLEsc {
    char ch;
    const char* lit;
    int len;
};

constexpr XMLEsc kXMLEsc[] = {
    {'&', "&amp;", 5}, {'<', "&lt;", 4}, {'>', "&gt;", 4}, {'"', "&quot;", 6}, {'\'', "&apos;", 6}};

const XMLEsc* xmlEscFor(char c) {
    for (const XMLEsc& row : kXMLEsc) {
        if (row.ch == c) return &row;
    }
    return nullptr;
}

int quantap_upnp_xml_escape(const char* in, int inLen, char* out, int outCap) {
    if (in == nullptr || inLen < 0) return 0;
    int64_t need64 = 1;
    for (int i = 0; i < inLen; ++i) {
        if (const XMLEsc* row = xmlEscFor(in[i])) {
            need64 += row->len;
        } else {
            need64 += 1;
        }
        if (need64 > quantap::pcm::kInt32Max) return 0;
    }
    const int need = static_cast<int>(need64);
    if (outCap <= 0 || out == nullptr) return need;
    if (need > outCap) return need;
    int o = 0;
    for (int i = 0; i < inLen; ++i) {
        if (const XMLEsc* row = xmlEscFor(in[i])) {
            std::memcpy(out + o, row->lit, static_cast<size_t>(row->len));
            o += row->len;
        } else {
            out[o++] = in[i];
        }
    }
    out[o] = '\0';
    return need;
}

int quantap_upnp_xml_unescape(const char* in, int inLen, char* out, int outCap) {
    if (in == nullptr || inLen < 0) return 0;
    // worst case 1:1
    const int64_t need64 = static_cast<int64_t>(inLen) + 1;
    if (need64 > quantap::pcm::kInt32Max) return 0;
    const int need = static_cast<int>(need64);
    if (outCap <= 0 || out == nullptr) return need;
    if (need > outCap) return need;
    int o = 0;
    int i = 0;
    while (i < inLen) {
        if (in[i] == '&') {
            int wrote = 0;
            if (const int used = quantap::textOps::decodeNumericRef(in, inLen, i, out + o, &wrote); used > 0) {
                o += wrote;
                i += used;
                continue;
            }
            struct Entity {
                const char* lit;
                int n;
                char ch;
            };
            static constexpr Entity kEnt[] = {
                {"&apos;", 6, '\''}, {"&quot;", 6, '"'}, {"&gt;", 4, '>'}, {"&lt;", 4, '<'}, {"&amp;", 5, '&'}};
            bool hit = false;
            for (const Entity& ent : kEnt) {
                if (i + ent.n > inLen) continue;
                if (std::memcmp(in + i, ent.lit, static_cast<size_t>(ent.n)) != 0) continue;
                out[o++] = ent.ch;
                i += ent.n;
                hit = true;
                break;
            }
            if (hit) continue;
        }
        out[o++] = in[i++];
    }
    out[o] = '\0';
    return o + 1;
}

int quantap_upnp_xml_element(
    const char* xml, int xmlLen, const char* localName, char* out, int outCap) {
    if (xml == nullptr || xmlLen <= 0 || localName == nullptr) return -1;
    const int nameLen = static_cast<int>(std::strlen(localName));
    if (nameLen <= 0) return -1;
    const std::string_view target(localName, static_cast<size_t>(nameLen));
    int depth = 0;
    bool capturing = false;
    int captureStart = 0;
    int captureDepth = 0;
    int i = 0;
    while (i < xmlLen) {
        if (xml[i] != '<') {
            ++i;
            continue;
        }
        if (i + 4 <= xmlLen && std::memcmp(xml + i, "<!--", 4) == 0) {
            const int end = findLiteral(xml, xmlLen, i + 4, "-->", 3);
            if (end < 0) return -1;
            i = end + 3;
            continue;
        }
        if (i + 9 <= xmlLen && std::memcmp(xml + i, "<![CDATA[", 9) == 0) {
            const int end = findLiteral(xml, xmlLen, i + 9, "]]>", 3);
            if (end < 0) return -1;
            i = end + 3;
            continue;
        }
        if (i + 2 <= xmlLen && xml[i + 1] == '?') {
            const int end = findLiteral(xml, xmlLen, i + 2, "?>", 2);
            if (end < 0) return -1;
            i = end + 2;
            continue;
        }
        if (i + 2 <= xmlLen && xml[i + 1] == '!') {
            bool dummy = false;
            const int end = scanStartTagEnd(xml, xmlLen, i + 2, &dummy);
            if (end < 0) return -1;
            i = end + 1;
            continue;
        }
        if (i + 2 <= xmlLen && xml[i + 1] == '/') {
            const int closeIdx = i;
            int endPos = 0;
            const char* localPtr = nullptr;
            int localLen = 0;
            bool overlong = false;
            (void)readLocalName(xml, xmlLen, i + 2, &endPos, &localPtr, &localLen, &overlong);
            if (depth > 0) --depth;
            if (capturing && depth == captureDepth - 1 && !overlong &&
                asciiIeq(std::string_view(localPtr, static_cast<size_t>(localLen)), target)) {
                return copyElementBody(xml + captureStart, closeIdx - captureStart, out, outCap);
            }
            bool dummy = false;
            const int gt = scanStartTagEnd(xml, xmlLen, endPos, &dummy);
            if (gt < 0) return -1;
            i = gt + 1;
            continue;
        }
        int endPos = 0;
        const char* localPtr = nullptr;
        int localLen = 0;
        bool overlong = false;
        const int rawNameLen = readLocalName(xml, xmlLen, i + 1, &endPos, &localPtr, &localLen, &overlong);
        bool selfClosing = false;
        const int gt = scanStartTagEnd(xml, xmlLen, endPos, &selfClosing);
        if (gt < 0) return -1;
        if (rawNameLen == 0) {
            i = gt + 1;
            continue;
        }
        ++depth;
        if (depth > kMaxXMLDepth) return -1;
        if (!capturing && !overlong &&
            asciiIeq(std::string_view(localPtr, static_cast<size_t>(localLen)), target)) {
            if (selfClosing) return copyBytesNeed("", 0, out, outCap);
            capturing = true;
            captureStart = gt + 1;
            captureDepth = depth;
        }
        if (selfClosing) --depth;
        i = gt + 1;
    }
    return -1;
}

int quantap_upnp_xml_tag_prefix(
    const char* xml, int xmlLen, const char* prefix, char* out, int outCap) {
    if (xml == nullptr || xmlLen <= 0 || prefix == nullptr) return -1;
    const int prefixLen = static_cast<int>(std::strlen(prefix));
    if (prefixLen <= 0) return -1;
    for (int i = 0; i + 1 + prefixLen <= xmlLen; ++i) {
        if (xml[i] != '<') continue;
        if (!asciiIeq(std::string_view(xml + i + 1, static_cast<size_t>(prefixLen)),
                      std::string_view(prefix, static_cast<size_t>(prefixLen))))
            continue;
        int p = i + 1 + prefixLen;
        char name[256];
        int n = 0;
        while (p < xmlLen && n < 255) {
            const char c = xml[p];
            if (std::isalnum(static_cast<unsigned char>(c))) {
                name[n++] = c;
                ++p;
            } else {
                break;
            }
        }
        if (n == 0) return -1;
        return copyBytesNeed(name, n, out, outCap);
    }
    return -1;
}

} // extern "C"

namespace {

using quantap::textOps::collectPacked;
using quantap::textOps::escapeXML;
using quantap::upnp::kSOAPEnvelopeClose;
using quantap::upnp::kSOAPEnvelopeOpen;

constexpr const char kScpdActionArg[] =
    "    <argumentList>\n"
    "      <argument>\n"
    "        <name>InstanceID</name>\n"
    "        <direction>in</direction>\n"
    "        <relatedStateVariable>A_ARG_TYPE_InstanceID</relatedStateVariable>\n"
    "      </argument>\n"
    "    </argumentList>\n";

std::string escapeOrEmpty(const char* raw) { return escapeXML(raw); }

} // namespace

extern "C" {

int quantap_upnp_xml_soap_response(
    const char* service,
    const char* action,
    const char* inner,
    char* out,
    int outCap) {
    if (service == nullptr) service = "";
    if (action == nullptr) action = "";
    if (inner == nullptr) inner = "";
    std::string xml;
    xml += kSOAPEnvelopeOpen;
    xml += "    <u:";
    xml += action;
    xml += "Response xmlns:u=\"";
    xml += service;
    xml += "\">";
    xml += inner;
    xml += "</u:";
    xml += action;
    xml += "Response>\n";
    xml += kSOAPEnvelopeClose;
    return copyCStrNeed(xml, out, outCap);
}

int quantap_upnp_soap_body_is_fault(const char* xml, int xmlLen) {
    if (xml == nullptr || xmlLen <= 0) return 0;
    return quantap_upnp_xml_element(xml, xmlLen, "Fault", nullptr, 0) >= 0 ? 1 : 0;
}

int quantap_upnp_soap_fault_error_code(const char* xml, int xmlLen) {
    if (quantap_upnp_soap_body_is_fault(xml, xmlLen) == 0) return 0;
    char buf[16] = {};
    const int n = quantap_upnp_xml_element(xml, xmlLen, "errorCode", buf, static_cast<int>(sizeof(buf)));
    if (n <= 0 || n >= static_cast<int>(sizeof(buf))) return 0;
    int code = 0;
    for (int i = 0; i < n; ++i) {
        if (buf[i] < '0' || buf[i] > '9') return 0;
        code = code * 10 + (buf[i] - '0');
        if (code > 9999) return 0;
    }
    return code;
}

int quantap_upnp_xml_soap_fault(int errorKind, char* out, int outCap) {
    const int code = quantap_upnp_error_code(errorKind);
    const char* desc = quantap_upnp_error_description(errorKind);
    const std::string esc = escapeOrEmpty(desc);
    std::string xml;
    xml += kSOAPEnvelopeOpen;
    xml += "    <s:Fault>\n"
           "      <faultcode>s:Client</faultcode>\n"
           "      <faultstring>UPnPError</faultstring>\n"
           "      <detail>\n"
           "        <UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\">\n"
           "          <errorCode>";
    xml += std::to_string(code);
    xml += "</errorCode>\n"
           "          <errorDescription>";
    xml += esc;
    xml += "</errorDescription>\n"
           "        </UPnPError>\n"
           "      </detail>\n"
           "    </s:Fault>\n";
    xml += kSOAPEnvelopeClose;
    return copyCStrNeed(xml, out, outCap);
}

int quantap_upnp_xml_device_description(
    const char* deviceType,
    const char* friendlyName,
    const char* uuid,
    const char* urlBase,
    const char* manufacturer,
    const char* servicesPacked,
    int servicesPackedLen,
    char* out,
    int outCap) {
    if (deviceType == nullptr) deviceType = "";
    if (uuid == nullptr) uuid = "";
    if (urlBase == nullptr) urlBase = "";
    if (manufacturer == nullptr) manufacturer = "";
    const std::string type = escapeOrEmpty(deviceType);
    const std::string friendly = escapeOrEmpty(friendlyName);
    const std::string id = escapeOrEmpty(uuid);
    const std::string base = escapeOrEmpty(urlBase);
    const std::string maker = escapeOrEmpty(manufacturer);
    std::vector<std::string> fields;
    collectPacked(servicesPacked, servicesPackedLen, &fields);
    std::string serviceXML;
    for (size_t i = 0; i + 3 < fields.size(); i += 4) {
        const std::string serviceType = escapeOrEmpty(fields[i].c_str());
        const std::string serviceID = escapeOrEmpty(fields[i + 1].c_str());
        const std::string scpd = escapeOrEmpty(fields[i + 2].c_str());
        const std::string control = escapeOrEmpty(fields[i + 3].c_str());
        serviceXML += "      <service>\n"
                      "        <serviceType>";
        serviceXML += serviceType;
        serviceXML += "</serviceType>\n"
                      "        <serviceId>urn:upnp-org:serviceId:";
        serviceXML += serviceID;
        serviceXML += "</serviceId>\n"
                      "        <SCPDURL>";
        serviceXML += scpd;
        serviceXML += "</SCPDURL>\n"
                      "        <controlURL>";
        serviceXML += control;
        serviceXML += "</controlURL>\n"
                      "        <eventSubURL>/events/";
        serviceXML += serviceID;
        serviceXML += "</eventSubURL>\n"
                      "      </service>\n";
    }
    std::string xml;
    xml += "<?xml version=\"1.0\"?>\n"
           "<root xmlns=\"urn:schemas-upnp-org:device-1-0\">\n"
           "  <specVersion><major>1</major><minor>0</minor></specVersion>\n"
           "  <URLBase>";
    xml += base;
    xml += "</URLBase>\n"
           "  <device>\n"
           "    <deviceType>";
    xml += type;
    xml += "</deviceType>\n"
           "    <friendlyName>";
    xml += friendly;
    xml += "</friendlyName>\n"
           "    <manufacturer>";
    xml += maker;
    xml += "</manufacturer>\n"
           "    <manufacturerURL>https://github.com/cpm-code/Quantap</manufacturerURL>\n"
           "    <modelDescription>Quantap DLNA</modelDescription>\n"
           "    <modelName>Quantap</modelName>\n"
           "    <modelNumber>0.1</modelNumber>\n"
           "    <UDN>uuid:";
    xml += id;
    xml += "</UDN>\n"
           "    <serviceList>\n";
    xml += serviceXML;
    xml += "    </serviceList>\n"
           "  </device>\n"
           "</root>";
    return copyCStrNeed(xml, out, outCap);
}

int quantap_upnp_xml_scpd(
    const char* actionNames,
    int actionNamesLen,
    const char* statePacked,
    int statePackedLen,
    char* out,
    int outCap) {
    std::vector<std::string> actions;
    collectPacked(actionNames, actionNamesLen, &actions);
    std::vector<std::string> stateFields;
    collectPacked(statePacked, statePackedLen, &stateFields);
    bool hasInstance = false;
    for (size_t i = 0; i + 1 < stateFields.size(); i += 2) {
        if (stateFields[i] == "A_ARG_TYPE_InstanceID") hasInstance = true;
    }
    if (!hasInstance) {
        stateFields.emplace_back("A_ARG_TYPE_InstanceID");
        stateFields.emplace_back("ui4");
    }
    std::string actionXML;
    for (const auto& name : actions) {
        actionXML += "  <action>\n"
                     "    <name>";
        actionXML += name;
        actionXML += "</name>\n";
        actionXML += kScpdActionArg;
        actionXML += "  </action>\n";
    }
    std::string stateXML;
    for (size_t i = 0; i + 1 < stateFields.size(); i += 2) {
        stateXML += "  <stateVariable sendEvents=\"no\">\n"
                    "    <name>";
        stateXML += stateFields[i];
        stateXML += "</name>\n"
                    "    <dataType>";
        stateXML += stateFields[i + 1];
        stateXML += "</dataType>\n"
                    "  </stateVariable>\n";
    }
    std::string xml;
    xml += "<?xml version=\"1.0\"?>\n"
           "<scpd xmlns=\"urn:schemas-upnp-org:device-1-0\">\n"
           "  <specVersion><major>1</major><minor>0</minor></specVersion>\n"
           "  <actionList>\n";
    xml += actionXML;
    xml += "  </actionList>\n"
           "  <serviceStateTable>\n";
    xml += stateXML;
    xml += "  </serviceStateTable>\n"
           "</scpd>";
    return copyCStrNeed(xml, out, outCap);
}

} // extern "C"
