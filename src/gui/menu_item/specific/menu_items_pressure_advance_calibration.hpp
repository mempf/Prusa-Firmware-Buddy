/// @file
#pragma once

#include "WindowMenuItems.hpp"
#include <WindowMenuInfo.hpp>
#include <gui/menu_item/menu_item_virtual_submenu.hpp>
#include <tool_index.hpp>

/// Turns the calibration of the pressure advance before a print on and off
class MI_PRESSURE_ADVANCE_CALIBRATION : public WI_ICON_SWITCH_OFF_ON_t {
public:
    MI_PRESSURE_ADVANCE_CALIBRATION();
    void OnChange(size_t) final;
};

class MI_SELECTED_PA : public WiInfo<40> {
public:
    explicit MI_SELECTED_PA(PhysicalToolIndex tool);
    void Loop() final;

private:
    PhysicalToolIndex tool_;
    StringViewUtf8Parameters<4> label_params_;
};

using MI_AUTO_PA_RESULTS = MenuItemVirtualSubmenu<N_("Auto PA results"), MI_SELECTED_PA, PhysicalToolIndex::count, PhysicalToolIndex::from_raw>;
