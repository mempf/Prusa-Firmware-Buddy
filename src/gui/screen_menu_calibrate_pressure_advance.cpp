/// @file
#include "screen_menu_calibrate_pressure_advance.hpp"

#include <MItem_tools.hpp>
#include <ScreenHandler.hpp>
#include <filament.hpp>
#include <gui/menu_item/menu_item_toggle_switch.hpp>
#include <gui/menu_item/specific/menu_items_pressure_advance_calibration.hpp>
#include <window_msgbox.hpp>
#include <limits>
#include <marlin_client.hpp>
#include <marlin_vars.hpp>
#include <meta_utils.hpp>
#include <screen_menu.hpp>
#include <tool_index.hpp>

namespace {

constexpr const char *calibration_label = N_("Calibrate pressure advance");
using Mask = unsigned;
static_assert(PhysicalToolIndex::count <= std::numeric_limits<Mask>::digits);

Mask loaded_tools() {
    Mask mask = 0;
    for (const auto tool : PhysicalToolIndex::all().skip_all_disabled()) {
        if (FilamentType::for_tool(tool.currently_selected_virtual_tool())) {
            mask |= 1u << tool.to_raw();
        }
    }
    return mask;
}

bool printer_ready() {
    return marlin_client::is_idle() && !marlin_vars().is_processing;
}

class ToolToggle : public MenuItemToggleSwitch {
public:
    explicit ToolToggle(size_t index)
        : MenuItemToggleSwitch(false, {}) {
        const auto tool = PhysicalToolIndex::from_raw(index);
        SetLabel(tool.display_name(label_params_));
    }

private:
    void toggled(Tristate) final {}
    StringViewUtf8Parameters<4> label_params_;
};

class Action : public IWindowMenuItem {
public:
    explicit Action(const char *text)
        : IWindowMenuItem(_(text)) {}

private:
    void click(IWindowMenu &) final {
        Screens::Access()->Get()->WindowEvent(nullptr, GUI_event_t::CHILD_CLICK, this);
    }
};

using SelectAll = WithConstructorArgs<Action, N_("Select all")>;
using Start = WithConstructorArgs<Action, N_("Start")>;
using Reset = WithConstructorArgs<Action, N_("Reset selected results")>;

template <typename>
class CalibrationMenu;

template <size_t... ix>
class CalibrationMenu<std::index_sequence<ix...>> final : public ScreenMenu<EFooter::On, MI_RETURN, MI_AUTO_PA_RESULTS, SelectAll, WithConstructorArgs<ToolToggle, ix>..., Start, Reset> {
    using Base = ScreenMenu<EFooter::On, MI_RETURN, MI_AUTO_PA_RESULTS, SelectAll, WithConstructorArgs<ToolToggle, ix>..., Start, Reset>;

public:
    CalibrationMenu()
        : Base(_(calibration_label)) {
        update();
    }

private:
    void windowEvent(window_t *sender, GUI_event_t event, void *param) final {
        if (event == GUI_event_t::CHILD_CLICK) {
            update(param);
            return;
        }
        if (event == GUI_event_t::LOOP) {
            update();
        }
        Base::windowEvent(sender, event, param);
    }

    void update(void *action = nullptr) {
        auto &select_all = this->template Item<SelectAll>();
        auto &start = this->template Item<Start>();
        auto &reset = this->template Item<Reset>();
        const Mask loaded = loaded_tools();
        const bool ready = !submitted_ && printer_ready();
        Mask selected = 0;
        bool lost_selection = false;
        const std::array<ToolToggle *, sizeof...(ix)> rows { &this->template Item<WithConstructorArgs<ToolToggle, ix>>()... };
        for (size_t i = 0; i < rows.size(); ++i) {
            auto &row = *rows[i];
            const Mask bit = 1u << i;
            const bool available = loaded & bit;
            row.set_enabled(available && ready);
            if (!available) {
                lost_selection |= row.value() == true;
                row.set_value(false, false);
            } else if (action == &select_all && ready) {
                row.set_value(true, false);
            }
            if (row.value() == true) {
                selected |= bit;
            }
        }

        select_all.set_enabled(ready && loaded != 0);
        start.set_enabled(ready && selected != 0);
        reset.set_enabled(ready && selected != 0);
        const bool resetting = action == &reset && reset.IsEnabled();
        if (((action == &start && start.IsEnabled()) || resetting) && !lost_selection) {
            if (resetting && MsgBoxQuestion(_("Clear saved PA results for the selected tools?"), Responses_YesNo, 1) != Response::Yes) {
                return;
            }
            ArrayStringBuilder<MAX_CMD_SIZE> command;
            command.append_printf("M574 %c%u", resetting ? 'R' : 'A', selected);
            if (gui_try_gcode_with_msg(command.str())) {
                submitted_ = true;
                Screens::Access()->close_screen();
            }
        }
    }

    bool submitted_ = false;
};

using ScreenCalibration = CalibrationMenu<std::make_index_sequence<PhysicalToolIndex::count>>;

} // namespace

MI_CALIBRATE_PRESSURE_ADVANCE::MI_CALIBRATE_PRESSURE_ADVANCE()
    : MI_SCREEN_BASE(ScreenFactory::Screen<ScreenCalibration>, calibration_label) {
    Loop();
}

void MI_CALIBRATE_PRESSURE_ADVANCE::Loop() {
    set_enabled(printer_ready());
}
