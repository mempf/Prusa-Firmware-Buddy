/// @file
#include "pressure_advance_calibration.hpp"

#include "pressure_advance_estimator.hpp"
#include "waveform_cache.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <utility>

#include <Marlin/src/Marlin.h>
#include <Marlin/src/gcode/gcode.h>
#include <Marlin/src/module/motion.h>
#include <Marlin/src/module/planner.h>
#include <Marlin/src/module/temperature.h>
#include <config_store/store_instance.hpp>
#include <feature/pressure_advance/pressure_advance_config.hpp>
#include <feature/tool_offset_calibration/tool_offset_calibration.hpp>
#include <feature/print_status_message/print_status_message_guard.hpp>
#include <feature/prusa/e-stall_detector.h>
#include <freertos/mutex.hpp>
#include <i18n.h>
#include <logging/log.hpp>
#include <mapi/motion.hpp>
#include <mapi/parking.hpp>
#include <metric.h>
#include <nozzle_cleaner.hpp>
#include <raii/lock_guard.hpp>
#include <raii/scope_guard.hpp>
#include <timing.h>
#include <tool/hotend/hotend.hpp>
#include <utils/atomic_circular_queue.hpp>
#include <utils/string_builder.hpp>

#include <option/has_pressure_advance_calibration.h>
#include <option/has_wastebin_fill_tracking.h>
#if HAS_WASTEBIN_FILL_TRACKING()
    #include <feature/wastebin_watcher/wastebin_watcher.hpp>
#endif

static_assert(HAS_PRESSURE_ADVANCE_CALIBRATION());

LOG_COMPONENT_DEF(PressureAdvanceCalib, logging::Severity::info);

// Step response measured with one pressure advance value
METRIC_DEF(metric_step_response, "pa_calib_step", METRIC_VALUE_CUSTOM, 0, METRIC_ENABLED);
// Calibrated pressure advance of a tool
METRIC_DEF(metric_result, "pa_calib", METRIC_VALUE_CUSTOM, 0, METRIC_ENABLED);

// The two below are enough to evaluate a measurement again outside of the printer.
// What the pattern of the step that follows is planned from, and the pressure advance it is extruded with
METRIC_DEF(metric_pattern, "pa_calib_pattern", METRIC_VALUE_CUSTOM, 0, METRIC_DISABLED);
// Each sample the step response is evaluated from, with the extruder position relative to the start of the pattern
METRIC_DEF(metric_sample, "pa_calib_sample", METRIC_VALUE_CUSTOM, 0, METRIC_DISABLED);

namespace pressure_advance_calibration {

namespace {

    constexpr uint8_t min_cycles = 2;
    constexpr uint8_t max_cycles = 8;

    // The moves of a pattern are queued in one go, with nothing taking the load cell samples away while that waits
    static_assert(2 * max_cycles + 1 < BLOCK_BUFFER_SIZE);

    /// [mm] The pressure advance only applies while the head moves, so the head goes back and forth by this much
    constexpr float wiggle = 0.4f;

    /// Where on the lane of the nozzle cleaner the measurement is done, as the Y of a G750 move.
    /// The calibration of the cleaner touches its wall with the load cell from this spot of the lane,
    /// so the nozzle hangs free there.
    constexpr float default_cleaner_y = X_NOZZLE_CLEANER_WALL_TOUCH_Y - Y_NOZZLE_CLEANER_ORIGIN;
    static_assert(default_cleaner_y >= Request::min_cleaner_y + wiggle / 2 && default_cleaner_y <= Request::max_cleaner_y - wiggle / 2);

    /// [mm/s] To the measurement spot and back
    constexpr int lane_feedrate = 50;

    /// [mm of filament] Pushed through before the measurement, to get rid of what has oozed out
    constexpr float prime_length = 5.0f;
    // Estimated group delay of the INDX head's ADS131M02 digital filter.
    constexpr float load_cell_delay = 0.0017f;

    /// [g] The force has to change at least this much between the two feedrates
    constexpr float min_force_step = 10.0f;

    /// [s] How long to wait for the samples of a finished pattern to get here from the load cell
    constexpr int32_t sample_delivery_timeout_us = 300'000;

    /// [mm/s^2] The pattern is not planned for the extruder accelerating any slower than this
    constexpr float min_e_acceleration = 20.0f;

    /// How long the outcome stays on the screen before whatever comes next replaces it
    constexpr int32_t outcome_display_time_ms = 2000;

    /// The log is written out in the background, with little room for what waits for that.
    /// So the lines of a longer listing are this far apart.
    constexpr int32_t log_line_spacing_ms = 30;

    std::array<std::optional<Request>, PhysicalToolIndex::count> requests;
    freertos::Mutex results_mutex;
    std::array<std::optional<SelectedResult>, PhysicalToolIndex::count> results;
    // Marlin idle callbacks may detect a spool change during a measurement or planner synchronization.
    std::array<uint32_t, PhysicalToolIndex::count> filament_generation {};

    struct ActiveAutoPa {
        PhysicalToolIndex tool;
        pressure_advance::Config config;
    };
    std::optional<ActiveAutoPa> active_auto_pa;

    WaveformConditions conditions_for(const Request &request) {
        return WaveformConditions::from_request(request.nozzle_temperature, request.feedrate, request.slow_feedrate, pressure_advance::get_axis_e_config().smooth_time);
    }

    SelectedResult selected_from(const WaveformCacheEntry &entry) {
        return { entry.pa, SelectedResult::WaveformStats { entry.error, entry.lag_s } };
    }

    void clear_selection(PhysicalToolIndex tool) {
        LockGuard lock(results_mutex);
        results[tool.to_raw()].reset();
    }

    void begin_measurement(PhysicalToolIndex tool, const Request &request) {
        if (request.diagnostic_sequence == DiagnosticSequence::none) {
            clear_selection(tool);
            if (!request.scan) {
                config_store().waveform_pa.set_to_default(tool.to_raw());
            }
        }
    }

    /// Hands the samples over from where the load cell is read to the marlin task
    class SampleQueue {
    public:
        /// To be called from where the load cell is read
        void push(const Sample &sample) {
            if (is_open_.load(std::memory_order_relaxed) && !queue_.enqueue(sample)) {
                overflowed_.store(true, std::memory_order_relaxed);
            }
        }

        void open() {
            Sample sample;
            while (pop(sample)) {
            }
            overflowed_ = false;
            is_open_ = true;
        }

        void close() {
            is_open_ = false;
        }

        [[nodiscard]] bool pop(Sample &sample) {
            return queue_.dequeue(sample);
        }

        /// @returns whether samples got lost because nobody was taking them out fast enough
        bool has_overflowed() const {
            return overflowed_;
        }

    private:
        // A fifth of a second of samples, the marlin task normally comes around much sooner
        AtomicCircularQueue<Sample, uint8_t, 64> queue_;
        std::atomic<bool> is_open_ = false;
        std::atomic<bool> overflowed_ = false;
    };

    SampleQueue sample_queue;

    /// How the force follows the flow in the step being measured, if that is to be logged
    ResponseCurve response_curve;

    /// @returns the slowest the extruder might accelerate during the pattern [mm/s^2]
    float e_acceleration(float slow_feedrate) {
        const auto &settings = planner.settings;
        float result = static_cast<float>(settings.max_acceleration_mm_per_s2[E_AXIS]);
        if (settings.max_filament_acceleration_mm_per_s2 > 0) {
            result = std::min(result, settings.max_filament_acceleration_mm_per_s2);
        }
        // The print acceleration is the one of the head. The extruder gets as much of it as it
        // travels more than the head, which is the least in the slow legs. Those take about
        // half a second, so the extruder travels about half of the slow feedrate in them.
        result = std::min(result, settings.acceleration * slow_feedrate * 0.5f / wiggle);
        return std::max(result, min_e_acceleration);
    }

    const char *to_string(StepResponseError error) {
        switch (error) {
        case StepResponseError::incomplete:
            return "extruder did not finish the pattern";
        case StepResponseError::unexpected_motion:
            return "extruder did not follow the pattern";
        case StepResponseError::weak_signal:
            return "force does not follow the flow";
        case StepResponseError::missing_samples:
            return "load cell samples missing";
        }
        return "";
    }

    Failure to_failure(StepResponseError error) {
        switch (error) {
        case StepResponseError::incomplete:
        case StepResponseError::unexpected_motion:
            return Failure::extruder_off_pattern;
        case StepResponseError::weak_signal:
            return Failure::weak_force;
        case StepResponseError::missing_samples:
            return Failure::samples_lost;
        }
        return Failure::samples_lost;
    }

    const char *to_string(SearchError error) {
        switch (error) {
        case SearchError::not_enough_data:
            return "not enough step responses";
        case SearchError::inconsistent:
            return "lag does not follow the pressure advance";
        case SearchError::noisy:
            return "step responses do not agree";
        case SearchError::out_of_range:
            return "out of range";
        }
        return "";
    }

    Failure to_failure(SearchError error) {
        switch (error) {
        case SearchError::not_enough_data:
        case SearchError::inconsistent:
            return Failure::inconsistent;
        case SearchError::noisy:
            return Failure::noisy;
        case SearchError::out_of_range:
            return Failure::out_of_range;
        }
        return Failure::inconsistent;
    }

    void wait_for_log() {
        const uint32_t start_ms = ticks_ms();
        while (ticks_diff(ticks_ms(), start_ms) < log_line_spacing_ms && !planner.draining()) {
            idle(true);
        }
    }

    /// Logs how the force follows the flow changes of the step just measured, in thousandths of the
    /// way from the force before a flow change to the settled one
    void log_response_curve(float pressure_advance) {
        static constexpr size_t points_per_line = 15;

        for (const auto direction : { ResponseCurve::Direction::rising, ResponseCurve::Direction::falling }) {
            for (size_t first = 0; first < ResponseCurve::size; first += points_per_line) {
                ArrayStringBuilder<points_per_line * 6 + 1> points;
                bool is_empty = true;
                for (size_t i = first; i < std::min(first + points_per_line, ResponseCurve::size); i++) {
                    if (const auto value = response_curve.at(direction, i)) {
                        points.append_printf(" %i", static_cast<int>(std::lround(std::clamp(*value, -9.0f, 9.0f) * 1000)));
                        is_empty = false;
                    } else {
                        points.append_string(" -");
                    }
                }
                if (is_empty) {
                    continue;
                }
                log_info(PressureAdvanceCalib, "K=%.4f %s %i ms:%s", static_cast<double>(pressure_advance),
                    direction == ResponseCurve::Direction::rising ? "up" : "down",
                    static_cast<int>(std::lround((ResponseCurve::begin + first * ResponseCurve::resolution) * 1000)), points.str());
                wait_for_log();
            }
        }
    }

    /// Moves the nozzle along the lane of the nozzle cleaner, to a Y in the coordinates of its sequences
    void move_along_cleaner_lane(float y) {
        std::array<char, 32> gcode;
        snprintf(gcode.data(), gcode.size(), "G750 Y%.2f F%i", static_cast<double>(y), lane_feedrate);
        GcodeSuite::process_subcommands_now(gcode.data());
    }

    /// Extrudes the pattern with the given pressure advance and evaluates how the force responds.
    /// The head goes back and forth around center_y meanwhile.
    std::expected<StepResponse, Failure> measure_step_response(const Pattern &pattern, float pressure_advance, float smooth_time, float center_y, bool collect_curve, bool log_curve) {
        planner.synchronize();
        if (planner.draining()) {
            return std::unexpected(Failure::aborted);
        }
        pressure_advance::set_axis_e_config({ .pressure_advance = pressure_advance, .smooth_time = smooth_time });

        const float e_start = planner.get_axis_position_mm(E_AXIS);
        if (collect_curve) {
            response_curve.clear();
        }
        StepResponseAnalyzer analyzer({
            .pattern = pattern,
            .e_start = e_start,
            .pressure_advance = pressure_advance,
            .min_force_step = min_force_step,
            .force_delay = load_cell_delay,
            .curve = collect_curve ? &response_curve : nullptr,
        });
        const auto analyze_sample = [&](const Sample &sample) {
            analyzer.process(sample);
            if (std::isfinite(sample.e_position) && metric_record_is_due(&metric_sample)) {
                metric_record_custom_at_time(&metric_sample, sample.time_us, " f=%.1f,e=%.4f",
                    static_cast<double>(sample.force), static_cast<double>(sample.e_position - e_start));
            }
        };
        const auto analyze_samples = [&] {
            Sample sample;
            while (sample_queue.pop(sample)) {
                analyze_sample(sample);
            }
        };

        sample_queue.open();
        ScopeGuard close_queue = [] {
            sample_queue.close();
        };

        // The analyzer needs to see the extruder at rest first. And there is no point in extruding
        // anything if the load cell is not being read.
        {
            const uint32_t open_us = ticks_us();
            Sample sample;
            while (!sample_queue.pop(sample)) {
                if (planner.draining()) {
                    return std::unexpected(Failure::aborted);
                }
                if (ticks_diff(ticks_us(), open_us) > sample_delivery_timeout_us) {
                    log_error(PressureAdvanceCalib, "No load cell samples");
                    return std::unexpected(Failure::no_samples);
                }
                idle(true);
            }
            analyze_sample(sample);
        }

        MachinePosXYZE target = current_machine_position();
        for (uint8_t leg = 0; leg < pattern.leg_count(); leg++) {
            const float length = pattern.leg_length(leg);
            const float next_y = center_y + (target.y < center_y ? wiggle : -wiggle) / 2;
            const float distance = std::abs(next_y - target.y);
            target.y = next_y;
            target.e += length;

            // The feedrate of a move is the one of the head
            line_to_machine_pos(target, pattern.leg_feedrate(leg) * distance / length, { .ignore_e_factor = true });
            analyze_samples();
        }

        while (planner.processing() && !planner.draining()) {
            idle(true);
            analyze_samples();
        }
        if (planner.draining()) {
            return std::unexpected(Failure::aborted);
        }

        const uint32_t motion_end_us = ticks_us();
        while (!analyzer.is_finished() && ticks_diff(ticks_us(), motion_end_us) < sample_delivery_timeout_us) {
            idle(true);
            analyze_samples();
        }

        if (sample_queue.has_overflowed()) {
            log_warning(PressureAdvanceCalib, "Load cell samples lost");
        }

        // What the force did tells the most when it did not do what it should have
        if (log_curve) {
            log_response_curve(pressure_advance);
        }

        const auto response = analyzer.result();
        if (!response) {
            log_error(PressureAdvanceCalib, "K=%.4f: %s", static_cast<double>(pressure_advance), to_string(response.error()));
            return std::unexpected(to_failure(response.error()));
        }

        log_info(PressureAdvanceCalib, "K=%.4f: lag %.4f s (up %.4f, down %.4f, +-%.4f), force %.1f g, step %.1f g, %u changes",
            static_cast<double>(pressure_advance), static_cast<double>(response->lag), static_cast<double>(response->rising_lag),
            static_cast<double>(response->falling_lag), static_cast<double>(response->lag_deviation),
            static_cast<double>(response->slow_force), static_cast<double>(response->force_step), response->transitions);
        log_info(PressureAdvanceCalib, "K=%.4f: plateau drift g/s slow mean %.1f maxabs %.1f (%u), fast mean %.1f maxabs %.1f (%u)",
            static_cast<double>(pressure_advance),
            static_cast<double>(response->slow_plateau_drift.mean_slope), static_cast<double>(response->slow_plateau_drift.max_abs_slope),
            response->slow_plateau_drift.count,
            static_cast<double>(response->fast_plateau_drift.mean_slope), static_cast<double>(response->fast_plateau_drift.max_abs_slope),
            response->fast_plateau_drift.count);
        metric_record_custom(&metric_step_response, " k=%.4f,lag=%.4f,dev=%.3f,f=%.0f,n=%ui",
            static_cast<double>(pressure_advance), static_cast<double>(response->lag), static_cast<double>(response->lag_deviation),
            static_cast<double>(response->force_step), response->transitions);
        return *response;
    }

    /// Calibrates the pressure advance of the picked tool with its nozzle at the purge position
    std::expected<std::optional<float>, Failure> calibrate(PhysicalToolIndex tool, const Request &request, const WaveformConditions &conditions, PrintStatusMessageGuard &status, std::optional<SelectedResult::WaveformStats> &winning_stats) {
        if (PhysicalToolIndex::currently_selected_opt() != tool) {
            return std::unexpected(Failure::not_ready);
        }

        const float fast_feedrate = conditions.fast_feedrate;
        const float slow_feedrate = conditions.slow_feedrate;
        const float cleaner_y = std::clamp(request.cleaner_y.value_or(default_cleaner_y), Request::min_cleaner_y + wiggle / 2, Request::max_cleaner_y - wiggle / 2);
        const bool waveform_search = !request.scan && request.diagnostic_sequence == DiagnosticSequence::none;
        PressureAdvanceSearch search({
            .max_pressure_advance = Request::max_pressure_advance,
            .steps = request.steps,
            .diagnostic_sequence = request.diagnostic_sequence,
            .waveform_search = waveform_search,
        });

        uint8_t step = 0;
        status.update<PrintStatusMessage::Type::pressure_advance_calibrating>({ .testing = 0, .best = -1, .tool = tool.to_raw(), .trial = 0, .total = search.step_count() });

        Hotend::for_tool(tool).set_nozzle_target_temp(request.nozzle_temperature);
        if (!thermalManager.wait_for_hotend(tool, { .no_wait_for_cooling = false }) || planner.draining()) {
            return std::unexpected(Failure::aborted);
        }
        if (thermalManager.tooColdToExtrude(tool)) {
            return std::unexpected(Failure::not_ready);
        }

        // The pattern would look like a clogged nozzle clearing itself over and over
        BlockEStallDetection estall_blocker;

#if HAS_WASTEBIN_FILL_TRACKING()
        const float e_before = planner.get_axis_position_mm(E_AXIS);
        // Runs after the motion guard, so failed trials only count the extrusion that actually moved.
        ScopeGuard account_filament = [&] {
            WastebinWatcher::instance().account_extruded_filament(planner.get_axis_position_mm(E_AXIS) - e_before);
        };
#endif

        const pressure_advance::Config original_config = pressure_advance::get_axis_e_config();
        ScopeGuard restore_config = [&] {
            // Unlike synchronize(), this also waits for the moves of a stopped print to be thrown away
            planner.wait_for_motion_finish();
            pressure_advance::set_axis_e_config(original_config);
        };

        // Out of the silicone V-groove the purge position is in, and back there afterwards
        const MachinePosXYZE start = current_machine_position();
        ScopeGuard return_to_start = [&] {
            // The moves of a stopped print get thrown away. Planning one would only have the
            // firmware believe the head is where it is not.
            if (planner.draining()) {
                return;
            }
            MachinePosXYZE position = current_machine_position();
            position.y = start.y;
            line_to_machine_pos(position, static_cast<float>(lane_feedrate));
            planner.synchronize();
        };
        move_along_cleaner_lane(cleaner_y);
        if (planner.draining()) {
            return std::unexpected(Failure::aborted);
        }

        // The first extrusion also takes back the retraction the tool has been parked with
        mapi::extruder_move(prime_length, fast_feedrate);

        const MachinePosXYZE origin = current_machine_position();

        const PatternParams pattern_params {
            .slow_feedrate = slow_feedrate,
            .fast_feedrate = fast_feedrate,
            .acceleration = e_acceleration(slow_feedrate),
            .smooth_time = conditions.smooth_time,
            .cycles = std::clamp(request.cycles, min_cycles, max_cycles),
        };
        const Pattern pattern = plan_pattern(pattern_params);
        log_info(PressureAdvanceCalib, "T%u: %i C, %.2f/%.2f mm/s, %u cycles, %.1f mm of filament per step, at Y%.1f of the cleaner; settle 170/300 ms fast/slow",
            tool.to_raw(), request.nozzle_temperature, static_cast<double>(slow_feedrate), static_cast<double>(fast_feedrate),
            pattern.cycles, static_cast<double>(pattern.total_length()), static_cast<double>(cleaner_y));
        log_info(PressureAdvanceCalib, "T%u: load-cell delay correction %.1f ms", tool.to_raw(), 1000.0 * static_cast<double>(load_cell_delay));

        float best_k = 0;
        const auto next_pressure_advance = [&]() -> std::optional<float> {
            if (!request.scan) {
                return search.next(winning_stats ? std::optional(best_k) : std::nullopt);
            }
            if (step >= search.step_count()) {
                return std::nullopt;
            }
            const float first = std::clamp(request.scan->first, 0.0f, Request::max_pressure_advance);
            const float last = std::clamp(request.scan->last, 0.0f, Request::max_pressure_advance);
            return first + (last - first) * step / (search.step_count() - 1);
        };

        while (const auto pressure_advance = next_pressure_advance()) {
            status.update<PrintStatusMessage::Type::pressure_advance_calibrating>({
                .testing = *pressure_advance,
                .best = winning_stats ? best_k : -1.0f,
                .tool = tool.to_raw(),
                .trial = static_cast<uint8_t>(step + 1),
                .total = search.step_count(),
            });
            if (request.diagnostic_sequence != DiagnosticSequence::none) {
                log_info(PressureAdvanceCalib, "T%u: diagnostic trial %u/%u, K=%.4f",
                    tool.to_raw(), step + 1, search.step_count(), static_cast<double>(*pressure_advance));
            }
            metric_record_custom(&metric_pattern, " k=%.4f,s=%.3f,f=%.3f,a=%.0f,w=%.3f,c=%ui",
                static_cast<double>(*pressure_advance), static_cast<double>(pattern_params.slow_feedrate), static_cast<double>(pattern_params.fast_feedrate),
                static_cast<double>(pattern_params.acceleration), static_cast<double>(pattern_params.smooth_time), pattern_params.cycles);

            const auto response = measure_step_response(pattern, *pressure_advance, conditions.smooth_time, origin.y,
                waveform_search || request.log_response_curves, request.log_response_curves);
            if (!response) {
                return std::unexpected(response.error());
            }
            std::optional<float> error;
            if (waveform_search) {
                error = response_curve.waveform_error();
                if (!error || !std::isfinite(*error)) {
                    log_error(PressureAdvanceCalib, "K=%.4f: incomplete waveform score", static_cast<double>(*pressure_advance));
                    return std::unexpected(Failure::samples_lost);
                }
                log_info(PressureAdvanceCalib, "K=%.4f: worst-edge RMS %.2f%% (+10..40 ms)",
                    static_cast<double>(*pressure_advance), 100.0 * *error);
                metric_record_custom(&metric_step_response, " k=%.4f,err=%.4f",
                    static_cast<double>(*pressure_advance), static_cast<double>(*error));
                if (!winning_stats || *error < winning_stats->error) {
                    winning_stats = SelectedResult::WaveformStats { .error = *error, .lag_s = response->lag };
                    best_k = *pressure_advance;
                }
            }
            search.add(*pressure_advance, response->lag, error);
            step++;
        }

        if (request.diagnostic_sequence != DiagnosticSequence::none) {
            log_info(PressureAdvanceCalib, "T%u: diagnostic sequence complete; no PA fitted, stored or applied", tool.to_raw());
            return std::nullopt;
        }

        if (const auto line = search.fit()) {
            log_info(PressureAdvanceCalib, "T%u: lag %.4f s without pressure advance, %.3f s less per second of it, +-%.4f s",
                tool.to_raw(), static_cast<double>(line->lag_at_zero), static_cast<double>(-line->slope), static_cast<double>(line->residual));
        }

        const auto result = search.result();
        if (!result) {
            log_error(PressureAdvanceCalib, "T%u: %s", tool.to_raw(), to_string(result.error()));
            return std::unexpected(to_failure(result.error()));
        }
        if (waveform_search) {
            if (best_k == search.largest_tried()) {
                log_info(PressureAdvanceCalib, "T%u: waveform winner at upper edge; no higher K tested", tool.to_raw());
            }
            log_info(PressureAdvanceCalib, "T%u: zero-lag PA %.4f; waveform PA %.4f (RMS %.2f%%, lag %+.1f ms)",
                tool.to_raw(), static_cast<double>(*result), static_cast<double>(best_k), 100.0 * winning_stats->error, 1000.0 * winning_stats->lag_s);
            return std::optional(best_k);
        }
        return std::optional(*result);
    }

    std::expected<std::optional<float>, Failure> measure_and_report(PhysicalToolIndex tool, const Request &request, const WaveformConditions &conditions, std::optional<SelectedResult::WaveformStats> &winning_stats) {
        PrintStatusMessageGuard status;

        const auto generation = filament_generation[tool.to_raw()];
        auto result = calibrate(tool, request, conditions, status, winning_stats);
        if (generation != filament_generation[tool.to_raw()]) {
            result = std::unexpected(Failure::aborted);
        }

        if (result && !result->has_value()) {
            status.update<PrintStatusMessage::Type::none>({});
            return result;
        }

        if (result) {
            log_info(PressureAdvanceCalib, "T%u: pressure advance %.4f", tool.to_raw(), static_cast<double>(**result));
            metric_record_custom(&metric_result, ",tool=%u k=%.4f", tool.to_raw(), static_cast<double>(**result));
            status.update<PrintStatusMessage::Type::pressure_advance_calibrated>({ .progress = { .current = **result }, .tool = tool.to_raw() });

        } else if (result.error() == Failure::aborted) {
            return result;

        } else {
            // The message has nowhere else to carry what went wrong
            status.update<PrintStatusMessage::Type::pressure_advance_calibration_failed>({
                .progress = { .current = static_cast<float>(std::to_underlying(result.error())) },
                .tool = tool.to_raw(),
            });
        }

        const uint32_t shown_ms = ticks_ms();
        while (ticks_diff(ticks_ms(), shown_ms) < outcome_display_time_ms && !planner.draining()) {
            idle(true);
        }
        return result;
    }

    void store_selection(PhysicalToolIndex tool, const WaveformConditions &conditions, float pa, std::optional<SelectedResult::WaveformStats> stats) {
        LockGuard lock(results_mutex);
        if (stats) {
            config_store().waveform_pa.set(tool.to_raw(), { conditions, pa, stats->error, stats->lag_s });
        }
        results[tool.to_raw()] = SelectedResult { pa, stats };
    }

} // namespace

const char *to_string(Failure failure) {
    switch (failure) {
    case Failure::not_ready:
        return N_("printer not ready");
    case Failure::aborted:
        return N_("aborted");
    case Failure::no_samples:
        return N_("no load cell data");
    case Failure::samples_lost:
        return N_("load cell data lost");
    case Failure::extruder_off_pattern:
        return N_("extruder off its pattern");
    case Failure::weak_force:
        return N_("force does not follow the flow");
    case Failure::inconsistent:
        return N_("inconsistent force");
    case Failure::noisy:
        return N_("measurements disagree");
    case Failure::out_of_range:
        return N_("out of range");
    case Failure::_cnt:
        break;
    }
    return "";
}

bool is_enabled() {
    return config_store().pressure_advance_calibration.get();
}

void request(PhysicalToolIndex tool, const Request &request) {
    if (request.diagnostic_sequence == DiagnosticSequence::none) {
        clear_selection(tool);
    }
    requests[tool.to_raw()] = request;
    // Keep comparisons possible with existing sliced jobs, including any explicit C setting.
    requests[tool.to_raw()]->cycles = startup_cycles;
}

void run_requested(PhysicalToolIndex tool) {
    const auto request = std::exchange(requests[tool.to_raw()], std::nullopt);
    if (!request || !is_enabled()) {
        return;
    }
    const auto conditions = conditions_for(*request);
    if (!request->scan && !request->log_response_curves && request->diagnostic_sequence == DiagnosticSequence::none
        && PhysicalToolIndex::currently_selected_opt() == tool && !planner.draining()) {
        const auto cached = config_store().waveform_pa.get(tool.to_raw());
        if (cached.matches(conditions, Request::max_pressure_advance)) {
            LockGuard lock(results_mutex);
            results[tool.to_raw()] = selected_from(cached);
            log_info(PressureAdvanceCalib, "T%u: reusing waveform PA %.4f", tool.to_raw(), static_cast<double>(cached.pa));
            return;
        }
    }
    begin_measurement(tool, *request);
    const auto generation = filament_generation[tool.to_raw()];
    std::optional<SelectedResult::WaveformStats> stats;
    const auto result = measure_and_report(tool, *request, conditions, stats);
    if (result && *result && generation == filament_generation[tool.to_raw()] && !planner.draining()) {
        store_selection(tool, conditions, **result, stats);
    }
}

std::expected<std::optional<float>, Failure> run_now(const Request &request, bool cool_before_exit) {
    const auto tool = PhysicalToolIndex::currently_selected_opt();
    if (!tool) {
        return std::unexpected(Failure::not_ready);
    }
    begin_measurement(*tool, request);
    const auto generation = filament_generation[tool->to_raw()];
    if (!axes_home_level.is_homed(X_AXIS, AxisHomeLevel::imprecise) || !axes_home_level.is_homed(Y_AXIS, AxisHomeLevel::imprecise)) {
        return std::unexpected(Failure::not_ready);
    }

    Hotend &hotend = Hotend::for_tool(*tool);
    const auto original_target_temp = hotend.nozzle_target_temp();
    ScopeGuard restore_target_temp = [&] {
        hotend.set_nozzle_target_temp(original_target_temp);
    };

    mapi::park(mapi::get_parking_position(mapi::ParkPosition::nozzle_cleaner_approach));

    // Ends with the nozzle at the purge position
    if (!nozzle_cleaner::load_and_execute(nozzle_cleaner::Sequence::eject_blob)) {
        return std::unexpected(Failure::aborted);
    }

    const auto conditions = conditions_for(request);
    std::optional<SelectedResult::WaveformStats> stats;
    const auto result = measure_and_report(*tool, request, conditions, stats);

    // Gets rid of the blob, retracts and wipes the nozzle
    if (!nozzle_cleaner::load_and_execute(nozzle_cleaner::Sequence::purge_clean)) {
        return std::unexpected(Failure::aborted);
    }
    if (cool_before_exit && result) {
        planner.synchronize(); // Finish the wipe before cooling inside the cleaner.
        if (planner.draining()) {
            return std::unexpected(Failure::aborted);
        }
        const auto target = tool_offset_calibration::z_probing_temperature(*tool);
        thermalManager.setTargetHotend(target, *tool);
        const auto saved_speed = thermalManager.get_print_fan_speed();
        ScopeGuard restore_fan([&] { thermalManager.set_print_fan_speed(saved_speed); });
        thermalManager.set_print_fan_speed(255);
        if (!thermalManager.wait_for_hotend(*tool, { .no_wait_for_cooling = false })
            || planner.draining() || hotend.nozzle_target_temp() != target || !hotend.is_nozzle_temp_reached()) {
            log_warning(PressureAdvanceCalib, "T%u: cooldown to %d C interrupted", tool->to_raw(), target);
            if (!planner.draining()) {
                mapi::park(mapi::get_parking_position(mapi::ParkPosition::nozzle_cleaner_exit));
            }
            return std::unexpected(Failure::aborted);
        }
    }
    mapi::park(mapi::get_parking_position(mapi::ParkPosition::nozzle_cleaner_exit));

    if (generation != filament_generation[tool->to_raw()] || planner.draining()) {
        return std::unexpected(Failure::aborted);
    }
    if (result && *result) {
        store_selection(*tool, conditions, **result, stats);
    }
    return result;
}

std::optional<float> result(PhysicalToolIndex tool) {
    LockGuard lock(results_mutex);
    const auto &selected = results[tool.to_raw()];
    return selected ? std::optional(selected->pa) : std::nullopt;
}

std::optional<SelectedResult> selected_result(PhysicalToolIndex tool) {
    LockGuard lock(results_mutex);
    if (const auto &selected = results[tool.to_raw()]) {
        return selected;
    }
    const auto entry = config_store().waveform_pa.get(tool.to_raw());
    return entry.valid(Request::max_pressure_advance) ? std::optional(selected_from(entry)) : std::nullopt;
}

static bool apply_selected(PhysicalToolIndex tool) {
    // Marlin is the only writer. Don't consult the unqualified GUI fallback here.
    const auto selected = results[tool.to_raw()];
    if (!selected) {
        return false;
    }

    pressure_advance::Config config = pressure_advance::get_axis_e_config();
    // M572 can change W after G427. A waveform selected under another smoothing time is not applicable.
    if (selected->waveform && config_store().waveform_pa.get(tool.to_raw()).conditions.smooth_time != config.smooth_time) {
        return false;
    }
    if (config.pressure_advance != selected->pa) {
        const auto generation = filament_generation[tool.to_raw()];
        config.pressure_advance = selected->pa;
        planner.synchronize();
        if (planner.draining() || generation != filament_generation[tool.to_raw()] || PhysicalToolIndex::currently_selected_opt() != tool) {
            return false;
        }
        pressure_advance::set_axis_e_config(config);
    }
    return true;
}

bool apply() {
    active_auto_pa.reset();
    const auto tool = PhysicalToolIndex::currently_selected_opt();
    if (!tool || !is_enabled()) {
        return false;
    }

    const bool applied = apply_selected(*tool);
    if (!planner.draining() && PhysicalToolIndex::currently_selected_opt() == tool) {
        active_auto_pa = ActiveAutoPa { *tool, pressure_advance::get_axis_e_config() };
    }
    return applied;
}

void apply_for_spool_join(PhysicalToolIndex from, PhysicalToolIndex to) {
    const auto prior = std::exchange(active_auto_pa, std::nullopt);
    if (!is_enabled() || !prior || prior->tool != from || prior->config != pressure_advance::get_axis_e_config()) {
        return;
    }
    if (planner.draining() || PhysicalToolIndex::currently_selected_opt() != to) {
        log_warning(PressureAdvanceCalib, "T%u: spool join PA not applied; backup tool not ready", to.to_raw());
        return;
    }
    if (!apply()) {
        log_warning(PressureAdvanceCalib, "T%u: spool join PA not applied; keeping current settings", to.to_raw());
    } else {
        log_info(PressureAdvanceCalib, "T%u: applied spool join PA %.4f", to.to_raw(), static_cast<double>(pressure_advance::get_axis_e_config().pressure_advance));
    }
}

void reset() {
    requests.fill(std::nullopt);
    active_auto_pa.reset();
    LockGuard lock(results_mutex);
    results.fill(std::nullopt);
}

void invalidate_tool(PhysicalToolIndex tool) {
    ++filament_generation[tool.to_raw()];
    LockGuard lock(results_mutex);
    results[tool.to_raw()].reset();
    config_store().waveform_pa.set_to_default(tool.to_raw());
}

void process_sample(uint32_t time_us, float force, float e_position) {
    sample_queue.push({ .time_us = time_us, .force = force, .e_position = e_position });
}

} // namespace pressure_advance_calibration
