#pragma once

#include <stdint.h>

#include <optional>

#include "HistoryDecoder.h"

// Dish power draw. The only source is the per-second watt array in
// get_history; get_status carries no live power value, and the dish reports
// no voltage or current. Pure C++; host-tested in test/test_power.

namespace starlink {

struct StarlinkSnapshot;

// Above any dish's draw: such a value is a decoding or firmware fault.
constexpr float kMaxPlausiblePowerW = 1000.0f;
// How often the history is refetched while power is being watched, and how
// old a reading may get before it is no longer shown as current.
constexpr uint32_t kPowerPollMs = 5000;
constexpr uint32_t kPowerStaleMs = 15000;

// A dish that answers is drawing power, so 0 W is a placeholder rather than
// a reading. Negative, NaN, Inf and implausibly large values are invalid.
bool validPowerW(float w);

struct PowerSummary {
    std::optional<float> nowW;  // newest 1 s sample; empty if that one is invalid
    std::optional<float> minW;  // over the valid samples in the window
    std::optional<float> meanW;
    std::optional<float> maxW;
    uint16_t windowS = 0;  // seconds the dish's ring covers (900 = 15 min)
};

PowerSummary summarizePower(const DishHistory& h);

enum class PowerFetch : uint8_t { Never, Ok, NotReported, Failed, LowMemory };

// What the network task knows about power, published in the snapshot.
struct PowerTelemetry {
    PowerFetch last = PowerFetch::Never;  // outcome of the latest fetch
    bool hasSummary = false;
    PowerSummary summary;  // from the last successful fetch
    uint32_t okMs = 0;     // millis() of that fetch
};

enum class PowerStatus : uint8_t {
    Ok,
    Waiting,      // no fetch yet
    Stale,        // last reading too old, a new one is due
    Unreachable,  // the dish isn't answering
    NotReported,  // this dish's history has no power array
    Invalid,      // array present, newest sample unusable
    Failed,       // history request failed
    LowMemory,    // no room for the history response
};

struct PowerReading {
    PowerStatus status = PowerStatus::Waiting;
    std::optional<float> watts;  // set only when status is Ok

    bool ok() const { return status == PowerStatus::Ok; }
};

// The value that may be shown as "current" at `nowMs`.
PowerReading currentPower(const StarlinkSnapshot& snapshot, uint32_t nowMs);

const char* powerStatusText(PowerStatus s);

}  // namespace starlink
