/// @file
#pragma once

#include <MItem_menus.hpp>

class MI_CALIBRATE_PRESSURE_ADVANCE final : public MI_SCREEN_BASE {
public:
    MI_CALIBRATE_PRESSURE_ADVANCE();
    void Loop() final;
};
