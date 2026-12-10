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

/// Map path → HuntOffRateDownstream.
int quantap_tap_hunt_off_rate_action(
    double packHz, double mixHz, double measuredHz, int lost);

int quantap_tap_hunt_should_pack(int path);
int quantap_tap_hunt_should_reset_confirm(int previous, int next);
int quantap_tap_hunt_sticky_modified(int path);
int quantap_tap_hunt_should_clear_sticky_modified(int previous, int next);
int quantap_tap_hunt_should_clear_sticky_modified_on_hunt_arm(void);

/// Pure hunt/lock policy: modified24 && !floatPCMUnitDyadic.
/// Unit-dyadic on-grid must NOT count as shape-modified.
int quantap_tap_hunt_shape_off_grid_counts_as_modified(
    int modified24, int floatPCMUnitDyadic);

QUANTAP_C_BRIDGE_END
