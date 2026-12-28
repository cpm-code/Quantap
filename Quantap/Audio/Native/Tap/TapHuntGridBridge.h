#pragma once

#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

/// shapeOffGridCountsAsModified decision (path / offRateAction / packDisagreesMix + sticky/confirm + shapeOffGrid).
/// CaseIterable Int32 codes match TapHuntGridPath / HuntOffRateDownstream declaration order.

/// TapHuntGridPath CaseIterable order.
enum {
    quantapTapHuntPathPackAndVote = 0,
    quantapTapHuntPathHuntVoteOnly = 1,
    quantapTapHuntPathSkip = 2
};

/// HuntOffRateDownstream CaseIterable order.
enum {
    quantapHuntOffRatePackSteady = 0,
    quantapHuntOffRateHuntVoteOnly = 1,
    quantapHuntOffRateMuteDrop = 2
};

/// True when mix (hunt candidate) disagrees with the packed pipe rate.
int quantap_tap_hunt_pack_disagrees_mix(double packHz, double mixHz);

/// Off-rate mute path for one cadence window.
int quantap_tap_hunt_grid_path(
    double packHz, double mixHz, double measuredHz, int lost);

int quantap_tap_hunt_should_reset_confirm(int previous, int next);

QUANTAP_C_BRIDGE_END
