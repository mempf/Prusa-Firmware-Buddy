#pragma once
namespace buddy::standard_feedrates {
enum class Extruder { retract };
inline float current_extruder(Extruder) { return 30.f; }
} // namespace buddy::standard_feedrates
