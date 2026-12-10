#pragma once

#include <array>
#include <concepts>
#include <cstdint>
#include <type_traits>

namespace quantap::hostSession {

template <typename Session>
concept HostSessionPhase = requires(Session* session) {
    requires std::integral<std::remove_reference_t<decltype(session->op)>>;
    requires std::integral<std::remove_reference_t<decltype(session->phase)>>;
};

template <HostSessionPhase Session>
inline int32_t emit(Session* session, int32_t op, int phase) {
    session->op = op;
    session->phase = phase;
    return op;
}

template <HostSessionPhase Session>
inline int32_t finish(Session* session, int32_t doneOp, int donePhase) {
    return emit(session, doneOp, donePhase);
}

template <HostSessionPhase Session>
inline int32_t logThen(Session* session, int32_t logOp, int32_t logKind, int phase) {
    session->logKind = logKind;
    return emit(session, logOp, phase);
}

struct EmitRow {
    int phase;
    int32_t hostOp;
    int nextPhase;
};

template <HostSessionPhase Session, std::size_t N>
inline int32_t tryEmitRow(
    Session* session, const std::array<EmitRow, N>& rows, int32_t noRow = -1) {
    for (const EmitRow& row : rows) {
        if (session->phase == row.phase) {
            return emit(session, row.hostOp, row.nextPhase);
        }
    }
    return noRow;
}

template <HostSessionPhase Session>
inline int32_t afterDACWait(
    Session* session,
    int mayRetry,
    int32_t retryOp,
    int retryPhase,
    int32_t (*onReady)(Session*),
    int32_t (*onFail)(Session*)) {
    if (session->dacReady != 0) {
        return onReady(session);
    }
    if (mayRetry != 0 && session->localDACMode != 0) {
        return emit(session, retryOp, retryPhase);
    }
    return onFail(session);
}

} // namespace quantap::hostSession
