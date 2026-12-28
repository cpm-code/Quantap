#include "NativeTestAssert.hpp"
#include "AlbumBadgeHuntHintBridge.h"
#include "GridHuntListen.h"
#include "GridHuntListenState.h"
#include "HuntPackParkState.h"
#include "AudioDeadlineShared.h"
#include "CaptureChromePresentationBridge.h"
#include "MixPlaybackBridge.h"

namespace {

constexpr double kProduction[] = {
    kPCMRate44100, kPCMRate48000, kPCMRate88200, kPCMRate96000, kPCMRate176400, kPCMRate192000};
constexpr double kHiResFirst[] = {
    kPCMRate44100, kPCMRate88200, kPCMRate176400, kPCMRate48000, kPCMRate96000, kPCMRate192000};
constexpr double kHiResLadder[] = {
    kPCMRate88200, kPCMRate176400, kPCMRate192000, kPCMRate44100, kPCMRate48000, kPCMRate96000};
constexpr double kDescending[] = {
    kPCMRate192000, kPCMRate176400, kPCMRate96000, kPCMRate88200, kPCMRate48000, kPCMRate44100};
constexpr double kCustom[] = {
    kPCMRate192000, kPCMRate44100, kPCMRate96000, kPCMRate48000, kPCMRate176400, kPCMRate88200};

struct OrderCase {
    const double* rates;
    double losslessParkHz;
    double hiResParkHz;
};

const OrderCase kOrders[] = {
    {kProduction, kPCMRate44100, kPCMRate88200},
    {kHiResFirst, kPCMRate44100, kPCMRate88200},
    {kHiResLadder, kPCMRate44100, kPCMRate88200},
    {kDescending, kPCMRate48000, kPCMRate192000},
    {kCustom, kPCMRate44100, kPCMRate192000},
};

const int32_t kHints[] = {
    quantapAlbumBadgeHintNone,
    quantapAlbumBadgeHintLossless,
    quantapAlbumBadgeHintHiResLossless,
};

const int32_t kUnknownHints[] = {-1, 3, 99};

void resetHintAndOrder() {
    quantap_grid_hunt_set_album_badge_hint(quantapAlbumBadgeHintNone);
    quantap_grid_hunt_reset_order();
}

double parkHzForHint(int32_t hint, const OrderCase& order) {
    if (hint == quantapAlbumBadgeHintLossless) return order.losslessParkHz;
    if (hint == quantapAlbumBadgeHintHiResLossless) return order.hiResParkHz;
    return order.rates[0];
}

void applyOrder(const double* rates) {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_set_order(rates, 6), 1);
}

void testUnknownHintsClearToNone() {
    resetHintAndOrder();
    for (int32_t hint : kUnknownHints) {
        quantap_grid_hunt_set_album_badge_hint(quantapAlbumBadgeHintHiResLossless);
        quantap_grid_hunt_set_album_badge_hint(hint);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_album_badge_hint(), quantapAlbumBadgeHintNone);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_album_badge_hint_park_hz(), 0.0);
    }
}

void testParkHzFollowsHintFamilyAcrossOrders() {
    for (const OrderCase& order : kOrders) {
        for (int32_t hint : kHints) {
            resetHintAndOrder();
            applyOrder(order.rates);
            quantap_grid_hunt_set_album_badge_hint(hint);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_album_badge_hint(), hint);
            const double want = hint == quantapAlbumBadgeHintNone ? 0.0 : parkHzForHint(hint, order);
            QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_album_badge_hint_park_hz(), want);
        }
    }
    resetHintAndOrder();
}

void testColdParkUsesHintAcrossOrdersAndForceCold() {
    for (const OrderCase& order : kOrders) {
        for (int32_t hint : kHints) {
            for (int forceCold = 0; forceCold <= 1; ++forceCold) {
                resetHintAndOrder();
                applyOrder(order.rates);
                quantap_grid_hunt_set_album_badge_hint(hint);
                QuantapHuntPackParkState state{};
                quantap_hunt_pack_park_state_init(&state);
                double hz = 0;
                int32_t seeded = 1;
                quantap_hunt_pack_park_state_resolve_seed(&state, forceCold, &hz, &seeded);
                QUANTAP_NATIVE_EXPECT_NEAR_INCL(hz, parkHzForHint(hint, order));
                QUANTAP_NATIVE_EXPECT_EQ(seeded, 0);
            }
        }
    }
    resetHintAndOrder();
}

void testFileAndDbSeedsWinOverEveryHint() {
    for (int32_t hint : kHints) {
        for (int i = 0; i < 6; ++i) {
            resetHintAndOrder();
            quantap_grid_hunt_set_album_badge_hint(hint);

            QuantapHuntPackParkState file{};
            quantap_hunt_pack_park_state_init(&file);
            file.hasMusicFileSeed = 1;
            file.musicFileSeedHz = kProduction[i];
            file.historyEnabled = 1;
            file.hasIdentity = 1;
            file.identityTrusted = 1;
            file.hasDbLookup = 1;
            file.dbLookupHz = kPCMRate96000;
            double hz = 0;
            int32_t seeded = 0;
            quantap_hunt_pack_park_state_resolve_seed(&file, 0, &hz, &seeded);
            QUANTAP_NATIVE_EXPECT_NEAR_INCL(hz, kProduction[i]);
            QUANTAP_NATIVE_EXPECT_EQ(seeded, quantapCaptureRateOriginFile);

            QuantapHuntPackParkState db{};
            quantap_hunt_pack_park_state_init(&db);
            db.historyEnabled = 1;
            db.hasIdentity = 1;
            db.identityTrusted = 1;
            db.hasDbLookup = 1;
            db.dbLookupHz = kProduction[i];
            quantap_hunt_pack_park_state_resolve_seed(&db, 0, &hz, &seeded);
            QUANTAP_NATIVE_EXPECT_NEAR_INCL(hz, kProduction[i]);
            QUANTAP_NATIVE_EXPECT_EQ(seeded, quantapCaptureRateOriginDB);
        }
    }
    resetHintAndOrder();
}

void testHintPrioritizesFamilyInCandidateWalk() {
    resetHintAndOrder();
    quantap_grid_hunt_set_album_badge_hint(quantapAlbumBadgeHintLossless);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(kPCMRate192000, 0), kPCMRate44100);
    uint32_t tried = quantap_grid_hunt_mask_insert(0, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(kPCMRate192000, tried), kPCMRate48000);
    tried = quantap_grid_hunt_mask_insert(tried, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(kPCMRate192000, tried), kPCMRate176400);

    resetHintAndOrder();
    quantap_grid_hunt_set_album_badge_hint(quantapAlbumBadgeHintHiResLossless);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(kPCMRate44100, 0), kPCMRate88200);
    uint32_t hiResTried = quantap_grid_hunt_mask_insert(0, kPCMRate88200);
    hiResTried = quantap_grid_hunt_mask_insert(hiResTried, kPCMRate96000);
    hiResTried = quantap_grid_hunt_mask_insert(hiResTried, kPCMRate176400);
    hiResTried = quantap_grid_hunt_mask_insert(hiResTried, kPCMRate192000);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(kPCMRate44100, hiResTried), kPCMRate48000);

    for (int32_t hint : kHints) {
        resetHintAndOrder();
        uint32_t all = 0;
        for (int i = 0; i < 6; ++i) {
            all = quantap_grid_hunt_mask_insert(all, kProduction[i]);
        }
        quantap_grid_hunt_set_album_badge_hint(hint);
        QUANTAP_NATIVE_EXPECT_NEAR_INCL(
            quantap_grid_hunt_next_candidate(kPCMRate192000, all), 0.0);
    }
    resetHintAndOrder();
}

void testHintNoneLeavesProductionWalk() {
    resetHintAndOrder();
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_album_badge_hint(), quantapAlbumBadgeHintNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_album_badge_hint_park_hz(), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(quantap_grid_hunt_order_first_hz(), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR_INCL(
        quantap_grid_hunt_next_candidate(kPCMRate44100, 0), kPCMRate48000);
}

} // namespace

QUANTAP_NATIVE_TEST(AlbumBadgeHuntHintPolicyTests) {
    const int start = quantap::native_test::failureCount();
    testUnknownHintsClearToNone();
    testParkHzFollowsHintFamilyAcrossOrders();
    testColdParkUsesHintAcrossOrdersAndForceCold();
    testFileAndDbSeedsWinOverEveryHint();
    testHintPrioritizesFamilyInCandidateWalk();
    testHintNoneLeavesProductionWalk();
    resetHintAndOrder();
    return quantap::native_test::failureCount() - start;
}
