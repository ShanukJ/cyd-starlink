#include "Power.h"

#include <math.h>

#include "StarlinkSnapshot.h"

namespace starlink {

bool validPowerW(float w) { return isfinite(w) && w > 0.0f && w <= kMaxPlausiblePowerW; }

PowerSummary summarizePower(const DishHistory& h) {
    PowerSummary s;
    const size_t n = h.available(h.powerW);
    s.windowS = static_cast<uint16_t>(n < UINT16_MAX ? n : UINT16_MAX);
    double sum = 0;
    size_t valid = 0;
    float lo = INFINITY, hi = -INFINITY;
    for (size_t ago = 0; ago < n; ++ago) {
        const float w = h.ago(h.powerW, ago);
        if (!validPowerW(w)) continue;
        if (ago == 0) s.nowW = w;
        sum += w;
        valid++;
        if (w < lo) lo = w;
        if (w > hi) hi = w;
    }
    if (valid) {
        s.minW = lo;
        s.meanW = static_cast<float>(sum / valid);
        s.maxW = hi;
    }
    return s;
}

PowerReading currentPower(const StarlinkSnapshot& snapshot, uint32_t nowMs) {
    PowerReading r;
    const PowerTelemetry& p = snapshot.power;
    if (snapshot.state == LinkState::Unreachable) {
        r.status = PowerStatus::Unreachable;
    } else if (snapshot.state != LinkState::Online) {
        r.status = PowerStatus::Waiting;
    } else if (p.last == PowerFetch::NotReported) {
        r.status = PowerStatus::NotReported;
    } else if (p.hasSummary && nowMs - p.okMs <= kPowerStaleMs) {
        // One failed refetch doesn't blank a reading that is still fresh.
        r.watts = p.summary.nowW;
        r.status = r.watts ? PowerStatus::Ok : PowerStatus::Invalid;
    } else if (p.last == PowerFetch::Failed) {
        r.status = PowerStatus::Failed;
    } else if (p.last == PowerFetch::LowMemory) {
        r.status = PowerStatus::LowMemory;
    } else {
        r.status = p.hasSummary ? PowerStatus::Stale : PowerStatus::Waiting;
    }
    return r;
}

const char* powerStatusText(PowerStatus s) {
    switch (s) {
        case PowerStatus::Ok: return "Reported by the dish";
        case PowerStatus::Waiting: return "Waiting for the dish";
        case PowerStatus::Stale: return "Updating...";
        case PowerStatus::Unreachable: return "Dish unreachable";
        case PowerStatus::NotReported: return "This dish reports no power";
        case PowerStatus::Invalid: return "No valid reading";
        case PowerStatus::Failed: return "Could not read power";
        case PowerStatus::LowMemory: return "Not enough free memory";
    }
    return "";
}

}  // namespace starlink
