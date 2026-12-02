#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace pressure_advance_calibration {

/// Stored in the config journal. Zero temperature denotes an empty slot.
struct WaveformConditions {
    int32_t temperature;
    float fast_feedrate;
    float slow_feedrate;
    float smooth_time;

    static constexpr WaveformConditions from_request(int16_t temperature, float feedrate, std::optional<float> slow, float smooth_time) {
        const float fast = std::clamp(feedrate, 1.f, 8.f);
        return { temperature, fast, std::clamp(slow.value_or(fast * 0.1f), 0.2f, fast * 0.6f), smooth_time };
    }

    bool operator==(const WaveformConditions &) const = default;
};

struct WaveformCacheEntry {
    WaveformConditions conditions;
    float pa;
    float error;
    float lag_s;

    bool operator==(const WaveformCacheEntry &) const = default;

    bool valid(float max_pa) const {
        return conditions.temperature > 0 && std::isfinite(pa) && pa >= 0 && pa <= max_pa
            && std::isfinite(error) && error >= 0 && std::isfinite(lag_s);
    }

    bool matches(const WaveformConditions &requested, float max_pa) const {
        // Allow roundoff between a computed default slow rate and the same explicit G-code rate.
        return valid(max_pa) && conditions.temperature == requested.temperature && conditions.smooth_time == requested.smooth_time
            && std::abs(conditions.fast_feedrate - requested.fast_feedrate) < 0.00001f
            && std::abs(conditions.slow_feedrate - requested.slow_feedrate) < 0.00001f;
    }
};
static_assert(sizeof(WaveformCacheEntry) == 28);

} // namespace pressure_advance_calibration
