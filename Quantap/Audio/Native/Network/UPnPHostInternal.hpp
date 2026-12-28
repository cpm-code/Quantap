#pragma once

#include "TextOps.hpp"

#include <string_view>
#include <unistd.h>

namespace quantap::upnp {

inline std::string_view stripLocalSuffix(std::string_view host) {
    constexpr std::string_view kLocal = ".local";
    if (host.size() > kLocal.size()) {
        const std::string_view tail = host.substr(host.size() - kLocal.size());
        if (quantap::textOps::asciiIeq(tail, kLocal)) {
            return host.substr(0, host.size() - kLocal.size());
        }
    }
    return host;
}

inline bool isThisMachineHost(const char* host) {
    if (host == nullptr || host[0] == '\0') {
        return false;
    }
    char local[256];
    if (gethostname(local, sizeof(local)) != 0 || local[0] == '\0') {
        return false;
    }
    local[sizeof(local) - 1] = '\0';
    return quantap::textOps::asciiIeq(stripLocalSuffix(host), stripLocalSuffix(local));
}

} // namespace quantap::upnp
