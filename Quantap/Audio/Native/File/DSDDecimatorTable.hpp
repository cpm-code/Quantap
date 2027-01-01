#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace quantap::file {

inline constexpr double kDSDDecimatorKaiserBeta = 15.0;

struct DSDDecimatorTable {
    double cutoffHz = 0.0;
    bool minimumPhase = false;
    std::vector<double> halfTable;
    std::vector<double> fullTable;
};

struct DSDDecimatorTableKey {
    uint32_t dsdRate = 0;
    uint32_t ratio = 0;
    int32_t lowPassHz = 0;
    int32_t gainDb = 0;
    bool operator==(const DSDDecimatorTableKey& o) const {
        return dsdRate == o.dsdRate && ratio == o.ratio && lowPassHz == o.lowPassHz && gainDb == o.gainDb;
    }
};

std::shared_ptr<const DSDDecimatorTable> getOrBuildDSDDecimatorTable(
    uint32_t dsdRate,
    uint32_t ratio,
    int32_t lowPassHz,
    int32_t gainDb);

} // namespace quantap::file
