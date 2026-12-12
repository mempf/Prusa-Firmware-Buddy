#include "menu_items_pressure_advance_calibration.hpp"

#include <config_store/store_instance.hpp>
#include <feature/pressure_advance_calibration/pressure_advance_calibration.hpp>

MI_PRESSURE_ADVANCE_CALIBRATION::MI_PRESSURE_ADVANCE_CALIBRATION()
    : WI_ICON_SWITCH_OFF_ON_t(config_store().pressure_advance_calibration.get(), _("Auto Pressure Advance")) {}

void MI_PRESSURE_ADVANCE_CALIBRATION::OnChange(size_t) {
    config_store().pressure_advance_calibration.set(value());
}

MI_SELECTED_PA::MI_SELECTED_PA(PhysicalToolIndex tool)
    : WiInfo<40>({})
    , tool_(tool) {
    SetLabel(tool.display_name(label_params_));
    Loop();
}

void MI_SELECTED_PA::Loop() {
    const auto selected = pressure_advance_calibration::selected_result(tool_);
    if (!selected) {
        ChangeInformation("-");
        return;
    }
    ArrayStringBuilder<GetInfoLen()> sb;
    sb.append_printf("%.4f", static_cast<double>(selected->pa));
    if (selected->waveform) {
        sb.append_printf("  Lag %+.1fms  RMS %.2f%%", 1000.0 * selected->waveform->lag_s, 100.0 * selected->waveform->error);
    }
    ChangeInformation(sb.str());
}
