#pragma once

#include "HTTPWireBridge.h"
#include "NativeTestAssert.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace HTTPWireReceiveWaitPolicyTestsSupport {

struct WaitBox {
    dispatch_semaphore_t ready = nullptr;
    dispatch_semaphore_t got = nullptr;
    int32_t connected = 0;
    int32_t error = -1;
    int32_t len = 0;
    char bytes[8] = {};
};

inline int makeLoopbackListener(uint16_t* outPort) {
    const int listenFd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    QUANTAP_NATIVE_EXPECT(listenFd >= 0);
    if (listenFd < 0) return -1;
    int one = 1;
    setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr{};
    addr.sin_len = sizeof addr;
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || listen(listenFd, 1) != 0) {
        QUANTAP_NATIVE_EXPECT(false);
        close(listenFd);
        return -1;
    }
    socklen_t addrLen = sizeof addr;
    getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &addrLen);
    *outPort = ntohs(addr.sin_port);
    return listenFd;
}

} // namespace HTTPWireReceiveWaitPolicyTestsSupport
