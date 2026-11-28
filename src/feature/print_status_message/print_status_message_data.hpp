#pragma once

#include <memory>
#include <variant>
#include <option/has_pressure_advance_calibration.h>

struct PrintStatusMessageDataCustom {
    /// Should be an immutable string - once it's passed to the subsystem, it cannot be changed
    std::shared_ptr<const char[]> message;

    // Comparing addresses is enough - we're comparing identicality, not equality
    bool operator==(const PrintStatusMessageDataCustom &) const = default;
};

/// Universal progress report.
/// Note: We can use (current - initial_current) / (target - initial_current) to map this to actuall percentual progress,
/// assuming the client stores first current reported by the status message.
struct PrintStatusMessageDataProgress {
    /// Current amount of the property we're progressing.
    /// The unit can be whatever - percent, °C, mm, ...
    float current = 0;

    /// Target value we are aiming for
    float target = 0;

    bool operator==(const PrintStatusMessageDataProgress &) const = default;
};

struct PrintStatusMessageDataAxisProgress {
    PrintStatusMessageDataProgress progress;
    AxisEnum axis;

    bool operator==(const PrintStatusMessageDataAxisProgress &) const = default;
};

struct PrintStatusMessageDataToolProgress {
    PrintStatusMessageDataProgress progress;
    uint8_t tool;

    bool operator==(const PrintStatusMessageDataToolProgress &) const = default;
};

#if HAS_PRESSURE_ADVANCE_CALIBRATION()
struct PrintStatusMessageDataPaTrial {
    float testing;
    float best; // Negative until a completed waveform trial is available.
    uint8_t tool, trial, total;
    bool operator==(const PrintStatusMessageDataPaTrial &) const = default;
};
#endif

using PrintStatusMessageData = std::variant<std::monostate, PrintStatusMessageDataCustom, PrintStatusMessageDataProgress, PrintStatusMessageDataAxisProgress, PrintStatusMessageDataToolProgress
#if HAS_PRESSURE_ADVANCE_CALIBRATION()
    ,
    PrintStatusMessageDataPaTrial
#endif
    >;
