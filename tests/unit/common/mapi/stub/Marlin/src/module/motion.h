#pragma once
#include <core/types.h>
#include <initializer_list>

struct PrepareMoveHints {
    bool scale_feedrate = true;
    struct {
        bool ignore_e_factor = false;
    } move;
};

struct TestHomeLevel {
    bool homed = true;
    bool is_homed(AxisEnum, AxisHomeLevel) const { return homed; }
    bool is_homed(std::initializer_list<AxisEnum>, AxisHomeLevel) const { return homed; }
};

extern xyze_pos_t current_position;
extern TestHomeLevel axes_home_level;
void prepare_move_to(const xyze_pos_t &, float, const PrepareMoveHints &);
void do_homing_move(AxisEnum, float, float);
inline void report_current_position() {}
