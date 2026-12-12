/// @file
#include "PrusaGcodeSuite.hpp"

#include <feature/pressure_advance_calibration/pressure_advance_calibration.hpp>
#include <config_store/store_instance.hpp>
#include <marlin_server.hpp>
#include <marlin_vars.hpp>
#include <module/tool_change.h>
#include <tool/hotend/hotend.hpp>
#include <mapi/calibration_preamble.hpp>
#include <utils/string_builder.hpp>
#include <utils/variant_utils.hpp>

#include <option/has_spool_join.h>
#if HAS_SPOOL_JOIN()
    #include <module/prusa/spool_join.hpp>
#endif

#include <limits>

namespace {

bool run_selected_tools(uint16_t mask) {
    using pressure_advance_calibration::Request;
    if (marlin_vars().print_state.get() != marlin_server::State::Idle) {
        SERIAL_ERROR_MSG("M574 A: printer must be idle");
        return false;
    }

    const auto temperature_for = [](PhysicalToolIndex tool) -> std::optional<int16_t> {
        const auto slot = stdext::get_optional<VirtualToolIndex>(tool.currently_selected_virtual_tool());
        if (!tool.is_enabled() || !slot) {
            return std::nullopt;
        }
        const auto filament = config_store().get_filament_type(*slot);
        const auto temperature = filament.parameters().nozzle_temperature;
        if (filament == FilamentType::none || temperature < EXTRUDE_MINTEMP || temperature > Hotend::for_tool(tool).config().max_nozzle_temp) {
            return std::nullopt;
        }
        return temperature;
    };

    // Validate the entire selection before heating or moving.
    for (auto tool : PhysicalToolIndex::all()) {
        if ((mask & (1u << tool.to_raw())) && !temperature_for(tool)) {
            SERIAL_ERROR_MSG("M574 A: tool unavailable or no valid loaded filament preset");
            return false;
        }
    }

    const auto original = PhysicalToolIndex::currently_selected();
    marlin_server::FSM_Holder progress(PhaseWait::print_status_message);
    const mapi::CalibrationPreamble preamble {
        .tool_policy = mapi::CalibrationPreamble::ToolPolicy::keep_as_is,
        .on_step = [](auto) {},
    };
    if (!preamble.run()) {
        SERIAL_ERROR_MSG("M574 A: clearance or homing failed");
        return false;
    }
    for (auto tool : PhysicalToolIndex::all()) {
        if (!(mask & (1u << tool.to_raw()))) {
            continue;
        }
        const auto temperature = temperature_for(tool);
        if (!temperature || !tool_change(tool, tool_return_t::no_return)
            || PhysicalToolIndex::currently_selected_opt() != tool) {
            SERIAL_ERROR_MSG("M574 A: tool not ready, stopping");
            return false;
        }
        mask &= ~(1u << tool.to_raw());
        const Request request {
            .nozzle_temperature = *temperature,
            .feedrate = 8.0f,
            .cycles = pressure_advance_calibration::startup_cycles,
        };
        const auto result = pressure_advance_calibration::run_now(request, /*cool_before_exit=*/mask != 0);
        if (!result) {
            SERIAL_ERROR_START();
            SERIAL_ECHOLN(pressure_advance_calibration::to_string(result.error()));
            return false;
        }
    }
    if (!tool_change(stdext::to_variant(original), tool_return_t::no_return)) {
        SERIAL_ERROR_MSG("M574 A: could not restore original tool");
        return false;
    }
    return true;
}

} // namespace

/** \addtogroup G-Codes
 * @{
 */

/**
 *### M574: Calibrate pressure advance
 *
 * Only Core One INDX
 *
 * Asks for the pressure advance of a tool to be calibrated with the load cell. The calibration itself
 * is done by G427 when it has the tool in the nozzle cleaner, about to purge it. The tool alternates
 * between slow and fast extrusion. After checking the lag fit, automatic calibration chooses the
 * tested PA with the lowest worst-edge RMS force error. `M573 R` then puts the result to use.
 *
 * Measure at the requested print flow so the result can be compared with a printed test at that flow.
 *
 * Nothing may touch the nozzle during the measurement, so it is not done at the purge position, which
 * is inside the silicone V-groove, but further along the lane of the nozzle cleaner.
 *
 * Queued calibration requires M573 to be enabled; immediate calibration (`I`) does not.
 *
 *#### Usage
 *
 *    M574 [ S | T | F | V | L | C | N | Y | D | B | H | P | Q | I ]
 *    M574 A<mask>
 *    M574 R<mask>
 *
 *#### Parameters
 *
 * - `A` - Idle manual batch: bit mask of physical tools, used alone. Always measures.
 * - `R` - Idle reset: clear saved results for the selected loaded tools (same mask as `A`, used alone).
 * - `S` - Mapped slicer tool to calibrate (defaults to the picked tool). Queued requests with `S`
 *         also cover the mapped tool's Spool Join backups.
 * - `T` - Nozzle temperature to calibrate at [°C]. Required.
 * - `F` - Filament feedrate of the fastest flow of the print [mm/s]. Required.
 *         Limited to 1-8 mm/s. Unlike in a move, this is not mm/min.
 * - `V` - Accepted and ignored. Slicers send it and what it stands for has not been published.
 * - `L` - Slow filament feedrate [mm/s] (defaults to one tenth of fast, minimum 0.2)
 * - `C` - Cycles per pressure advance tried in immediate mode (2-8, defaults to 8).
 *         Queued startup and menu calibrations use six cycles.
 * - `N` - How many pressure advance values are tried (3-8, defaults to 8)
 * - `Y` - Where on the lane of the nozzle cleaner to measure, as the Y of a G750 move (76-93, defaults to 77).
 *         The purge position is at 87.
 * - `D` - Log how the force follows the flow with each pressure advance tried: its course around the
 *         flow changes, in thousandths of the way from the force before one to the settled force after it,
 *         a point every 10 ms.
 * - `B` - Diagnostic trials at 0.032, 0.044, 0.044, 0.032 s, without fitting, storing or applying PA.
 *         Requires `I`; cannot be combined with `H`, `N`, `P` or `Q`. Other measurement settings are unchanged.
 * - `H` - Diagnostic trials at 0.028, 0.032, 0.035, 0.038, 0.041, 0.044 s.
 *         Like `B`, but cannot be combined with `B`, `N`, `P` or `Q`.
 * - `P`, `Q` - Lowest and highest pressure advance [s] to try `N` evenly spread values of, instead of closing
 *         in on the result. For looking into how the force responds to the others, along with `D`.
 * - `I` - Calibrate the picked tool right away instead of leaving it to G427, and report the result.
 *         Works with the calibration turned off, too. X and Y have to be homed.
 *
 *#### Examples
 *
 *    M574 S0 V35 T215 F1.6 ; calibrate tool 0 at 215 °C, at 1.6 mm/s of filament, once G427 gets to it
 *    M574 T215 F5 I        ; calibrate the picked tool right now, at 5 mm/s
 *    M574 T215 F5 N8 P0.02 Q0.09 D I ; log the force response with 0.02, 0.03 ... 0.09 s of pressure advance
 */
void PrusaGcodeSuite::M574() {
    GCodeParser2 p;
    if (!p.parse_marlin_command()) {
        return;
    }

    if (p.has_option('A') || p.has_option('R')) {
        const char mode = p.has_option('A') ? 'A' : 'R';
        static_assert(PhysicalToolIndex::count <= 16);
        const auto mask = p.option<uint16_t>(mode, uint16_t { 1 }, uint16_t { (1u << PhysicalToolIndex::count) - 1 });
        if (!mask) {
            SERIAL_ERROR_MSG("M574: invalid tool mask");
            return;
        }
        for (char option = 'A'; option <= 'Z'; ++option) {
            if (option != mode && p.has_option(option)) {
                SERIAL_ERROR_MSG("M574: tool mask must be used alone");
                return;
            }
        }
        if (mode == 'A') {
            run_selected_tools(*mask);
            return;
        }
        if (marlin_vars().print_state.get() != marlin_server::State::Idle) {
            SERIAL_ERROR_MSG("M574 R: printer must be idle");
            return;
        }
        for (auto tool : PhysicalToolIndex::all()) {
            if ((*mask & (1u << tool.to_raw())) && (!tool.is_enabled() || !FilamentType::for_tool(tool.currently_selected_virtual_tool()))) {
                SERIAL_ERROR_MSG("M574 R: selected tool is unavailable or unloaded");
                return;
            }
        }
        for (auto tool : PhysicalToolIndex::all()) {
            if (*mask & (1u << tool.to_raw())) {
                pressure_advance_calibration::invalidate_tool(tool);
            }
        }
        return;
    }

    using OptionError = GCodeParser2::OptionError;
    const auto invalid = [](const auto &result) {
        return !result && result.error() == OptionError::parse_error;
    };

    const auto immediately = p.option_expected<bool>('I');
    const auto diagnostic = p.option_expected<bool>('B');
    const auto diagnostic_scan = p.option_expected<bool>('H');
    if (invalid(immediately) || invalid(diagnostic) || invalid(diagnostic_scan)) {
        return;
    }
    if (diagnostic.value_or(false) && diagnostic_scan.value_or(false)) {
        SERIAL_ERROR_MSG("M574: B and H cannot be combined");
        return;
    }
    using DiagnosticSequence = pressure_advance_calibration::DiagnosticSequence;
    const auto sequence = diagnostic.value_or(false) ? DiagnosticSequence::abba
        : diagnostic_scan.value_or(false)            ? DiagnosticSequence::pla_scan
                                                     : DiagnosticSequence::none;
    const bool run_now = immediately.value_or(false);
    if (sequence != DiagnosticSequence::none && !run_now) {
        SERIAL_ERROR_MSG("M574: diagnostic mode requires I");
        return;
    }

    if (!run_now && !pressure_advance_calibration::is_enabled()) {
        return;
    }

    const auto temperature = p.option_expected<int16_t>('T', static_cast<int16_t>(EXTRUDE_MINTEMP), std::numeric_limits<int16_t>::max());
    const auto feedrate = p.option_expected<float>('F', 0.0f);
    if (!temperature || !feedrate) {
        if (!invalid(temperature) && !invalid(feedrate)) {
            SERIAL_ERROR_MSG("M574: T and F are required");
        }
        return;
    }

    using Request = pressure_advance_calibration::Request;
    Request request {
        .nozzle_temperature = *temperature,
        .feedrate = *feedrate,
        .diagnostic_sequence = sequence,
    };

    const auto slow_feedrate = p.option_expected<float>('L', 0.0f);
    const auto cleaner_y = p.option_expected<float>('Y', Request::min_cleaner_y, Request::max_cleaner_y);
    if (invalid(slow_feedrate)
        || invalid(cleaner_y)
        || invalid(p.store_option_if_present('D', request.log_response_curves))
        || invalid(p.store_option_if_present('C', request.cycles))
        || invalid(p.store_option_if_present('N', request.steps))
        || invalid(p.option_expected<uint8_t>('S'))) {
        return;
    }
    if (slow_feedrate) {
        request.slow_feedrate = *slow_feedrate;
    }
    if (cleaner_y) {
        request.cleaner_y = *cleaner_y;
    }

    const auto scan_first = p.option_expected<float>('P', 0.0f, Request::max_pressure_advance);
    const auto scan_last = p.option_expected<float>('Q', 0.0f, Request::max_pressure_advance);
    if (invalid(scan_first) || invalid(scan_last)) {
        return;
    }
    if (scan_first.has_value() != scan_last.has_value()) {
        SERIAL_ERROR_MSG("M574: P and Q go together");
        return;
    }
    if (request.diagnostic_sequence != DiagnosticSequence::none && (p.option<uint8_t>('N').has_value() || scan_first || scan_last)) {
        SERIAL_ERROR_MSG("M574: diagnostic mode cannot be combined with N, P or Q");
        return;
    }
    if (scan_first) {
        request.scan = { .first = *scan_first, .last = *scan_last };
    }

    const auto target = p.option<uint8_t>('S');
#if HAS_SPOOL_JOIN()
    if (!run_now && target) {
        auto tool = stdext::get_optional<VirtualToolIndex>(GcodeSuite::get_target_virtual_from_optional(target, true));
        while (tool) {
            pressure_advance_calibration::request(tool->to_physical(), request);
            tool = spool_join.get_spool_2(*tool);
        }
        return;
    }
#endif

    const auto tool = stdext::get_optional<PhysicalToolIndex>(GcodeSuite::get_target_physical_from_optional(target, true));
    if (!tool) {
        return;
    }

    if (!run_now) {
        pressure_advance_calibration::request(*tool, request);
        return;
    }

    if (tool != PhysicalToolIndex::currently_selected_opt()) {
        SERIAL_ERROR_MSG("M574: only the picked tool can be calibrated right away");
        return;
    }

    const auto result = pressure_advance_calibration::run_now(request);
    ArrayStringBuilder<64> sb;
    if (result) {
        if (result->has_value()) {
            sb.append_printf("Pressure advance T%u: %.4f", tool->to_raw(), static_cast<double>(**result));
        } else {
            sb.append_printf("PA diagnostic T%u complete; stored PA unchanged", tool->to_raw());
        }
        SERIAL_ECHO_START();
    } else {
        sb.append_printf("M574: %s", pressure_advance_calibration::to_string(result.error()));
        SERIAL_ERROR_START();
    }
    SERIAL_ECHO(sb.str());
    SERIAL_EOL();
}

/** @}*/
