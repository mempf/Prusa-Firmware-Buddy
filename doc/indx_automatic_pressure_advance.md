# Automatic pressure advance for CORE One INDX

This experimental port is based on the pressure-advance implementation in
[hyiger's calibration source at bc83c638](https://github.com/hyiger/Prusa-Firmware-Buddy/tree/bc83c63829442774995ef184522ae6472bcf83be/src/feature/pressure_advance_calibration),
ported to v8.0.3-beta.
It is enabled at build time only for CORE One INDX, not CORE One L INDX.

Automatic calibration is **off by default**. Enable it with **Settings > Auto
Pressure Advance**, or:

```gcode
M573 S1 ; enable automatic PA; this setting survives restarts
M573    ; report the setting and available per-tool results
```

Disable automatic use with `M573 S0`. A successful normal waveform calibration
is saved for that physical tool across prints and power cycles. Unloading or
changing that tool's filament invalidates it, even for the same material type.
The firmware cannot detect an unreported spool swap while powered off.

## Calibrating from the printer

With the printer idle, open **Filament > Calibrate pressure advance**. Select
one or more loaded tools (or **Select all**) and choose **Start**. This always
measures again, even with automatic PA disabled. Each tool uses its loaded
filament preset's **printing** temperature and 0.8/8 mm/s slow/fast filament
speed. A custom slicer temperature can therefore require a new startup
measurement. The serial equivalent is `M574 A5` for physical T0 and T2
(mask `1 + 4`). On failure the batch stops rather than trying the next tool.
After each menu measurement, the cleaner sweeps out the calibration waste,
performs the stock 25 mm purge, autoretracts and wipes. Between selected
tools only, it stays at the end of the wipe inside the cleaner (stock position:
4.5 mm past the purge spot) with the print fan at 100% until the nozzle reaches
the print-start Z-probing target (the lower of the filament preheat temperature
and 150 °C). It then restores the previous fan speed before exiting. This wait
does not run after the last tool, during print startup or for standalone
diagnostics.

**Auto PA results** opens the same per-tool readout as **Tune** during a print.
To discard saved results, check the affected tools, choose **Reset selected
results**, then confirm. **Select all** targets every loaded tool. Reset does
not move or heat the printer or change active PA. The next enabled startup
request for a cleared tool must measure again.

## Slicer setup

Before `G427`, the machine start G-code must request calibration for each used
tool, supplying its filament temperature and feedrate:

```gcode
M574 S0 V35 T215 F1.6 ; example: slicer tool 0, 215 C, 1.6 mm/s of filament
```

`F` is filament speed in **mm/s**, not mm/min. `V35` is accepted but ignored.
The supplied [Orca start template](./indx_orcaslicer_start.gcode) already emits
these requests for used non-TPU tools. Existing PrusaSlicer profiles may do so
too; check the exported G-code. When enabled, calibration runs during the
tool-preparation stage of `G427`, before its normal purge and cleaning. An
ordinary request reuses the saved measurement only when temperature, effective
slow and fast filament speeds, and PA smoothing match. Otherwise the printer
measures again. A cache hit skips the PA measurement, not normal tool preparation.
Each queued slicer-tool request also covers that tool's configured Spool Join
backups. Each physical tool measures or reuses its own matching result.

Following [hyiger's PA follow-up](https://github.com/hyiger/Prusa-Firmware-Buddy/commit/f84c144314),
calibration extrusion counts toward wastebin fill. On 9.1.0, the estimate
scales with the measured filament length using Prusa's stock purge volume.
It leaves one reference pellet of headroom so the normal cleaner sequence
can trigger the empty-bin prompt.
Cache hits add no calibration waste, and the normal purge is not included in
this estimate. Scored waveform trials also emit a separate `pa_calib_step`
metric point with `k` and `err` (`err` is a fraction, not a percent).

Calibration uses hyiger's estimated 1.7 ms INDX load-cell ADC
filter delay to align the force curve and correct the lag fit. It does not
subtract a fixed amount from K. Results from the uncorrected build are not
reused. For an A/B comparison, use **Start** from the menu on the same loaded
tool in each build to force a fresh measurement.

In each filament's start G-code, put `M573 R` immediately **after** its existing
`M572` pressure-advance command:

```gcode
M572 S0.036 ; example profile PA, retain the actual filament's value
M573 R     ; replace it with this print's measured value if available and enabled
```

Check this ordering at initial use and subsequent tool changes in the exported
G-code. A later `M572` or `M900 K` would overwrite the measured value.
The machine start template requests measurement; the filament G-code applies it.
`M573 R` does not measure anything. If automatic PA is disabled or no successful
measurement exists for the picked tool, it leaves the current PA unchanged.
If Spool Join takes over while the PA configuration set or left in place by
`M573 R` is still active, the backup uses its own applicable result. If
none is available, the handoff leaves the active PA unchanged.

## Measurement and limitations

The nozzle moves out of the silicone purge groove into the cleaner's free lane.
Small Y movements accompany alternating slow and fast extrusion while the load
cell records force and extruder position. Several PA values are tried to estimate
the value that removes the force-response delay. Following
[hyiger's print-flow change](https://github.com/hyiger/Prusa-Firmware-Buddy/commit/db07b1331b4506087f3b226c75e730ee1874e0bf),
fast speed uses `M574 F` limited to 1-8 mm/s of filament.
Slow speed defaults to one tenth of fast, with a 0.2 mm/s floor.
For example, `F8` measures 0.8/8 mm/s. There is no separate `U` cap:
if an older script relied on `F8 U6`, use `F6` instead. Set `F6 L1.5`
to reproduce the 1.5/6 mm/s pair used in earlier tests.
Calibration still defaults to eight PA values
and a 5 ms weighted RMS fit residual.

Startup and menu measurements use **six slow/fast cycles per K**, with up to
12 measured transitions. Queued startup requests use six cycles even if
existing G-code supplies `C`; standalone immediate `M574 I` still defaults to
eight and accepts `C` to override it.
Transition lags are averaged separately for rising and falling flow, those two
averages are combined, and all PA points feed the existing weighted fit.
There is no additional averaging of complete calibration runs. Missing-data,
weak-signal, implausible-slope and PA-range checks are unchanged.
The larger residual tolerance can accept noisier results; it is not an accuracy
guarantee and does not remove a systematic measurement bias.

### Longer-settling experiment

The long-settle comparison build doubled settling allowances to 340 ms after increasing flow and
600 ms after decreasing flow, from 170/300 ms. The measurement plateaus remain
80 ms long. Flow, PA point count, cycle count, fit tolerance, weighting and zero
force-delay compensation are unchanged from the preceding 6 mm/s / 5 ms build.
The optional `M574 D` curve recorder retains about one second of samples instead
of half a second, so longer settling does not discard the start of a transition.

Every successfully fitted plateau also has its force slope measured. Each
successful pattern logs a `plateau drift g/s` summary separately for slow and
fast flow: signed mean slope, largest absolute slope, and plateau count.
The lead-in contributes an additional slow plateau, so a complete 8-cycle
pattern normally reports 9 slow and 8 fast plateaus. These summaries are logged
after motion rather than emitting a line during every plateau.
Drift is diagnostic only and does not change result acceptance.
A slope of 100 g/s means approximately 8 g of force change over an 80 ms plateau.
Noise also contributes to these short-window slopes; compare repeated patterns,
both flow directions, and drift relative to the logged force step.

This experiment uses more filament and time. At 6 mm/s fast and 1.5 mm/s slow,
the added steady-flow settling segments alone contribute about 11.8 mm of
filament and 3.8 seconds per 8-cycle pattern, before acceleration overhead.
Compare the same filament/tool/temperature against the previous firmware and
record whether PA shifts or the plateau drift remains significant.
No fixed force-delay correction or different rising/falling weighting is added.

The focused eight-probe short-settle build restores the original **170/300 ms**
allowances while retaining the same waveform score, probe schedule, 80 ms
plateaus and drift diagnostics. Compare both builds with the same fixed-K
scan and `D` enabled. Compare scores from the curves for the same K values,
not just the zero-lag fit printed by a `P`/`Q` scan.

### Fixed-order PLA diagnostic

`M574 B I` runs exactly four trials at **0.032, 0.044, 0.044, 0.032 s**.
This checks the manually preferred range directly and repeats each value at
different positions in the run. It does not adapt the probes to measured lag
or fit a final PA. Normal calibration is unchanged when `B` is absent.
`B` requires immediate mode (`I`) and rejects `N`, `P` and `Q`.

For the PLA experiment, with physical T1 (UI Tool 2) already picked, X/Y homed,
and the printer idle outside a print, send this manual console command:

```gcode
M574 S1 T215 F6 L1.5 C8 B D I
```

This is not a complete standalone print or filament-start script. Verify that
the selected tool contains the intended PLA and that it supports this flow.
Each trial retains eight cycles, the settling allowances of the installed build
and 80 ms plateaus. There is one cleaner entry, one initial prime and one final
cleanup for the entire sequence, rather than four separate immediate runs.

Each trial logs its ordinal, PA, rising/falling/combined lag, transition
deviation, slow force, force step and plateau drift. `D` also logs averaged,
normalized rising/falling response curves in 10 ms bins, not raw force samples.
Compare the first and last 0.032 trials and the two middle 0.044 trials before
attributing differences to PA. The preceding PLA fit predicts about +15.7 ms
lag at 0.032; this sequence measures that prediction directly.

Successful diagnostics report completion, not a calibrated PA. They preserve
stored per-tool results on both success and failure, and restore the previous
active PA configuration and heater target using the normal cleanup path.
They work with automatic PA disabled. Do not follow this experiment with
`M573 R`: it could apply an older stored result, not one from this diagnostic.

### Six-value PLA diagnostic scan

`M574 H I` runs exactly **0.028, 0.032, 0.035, 0.038, 0.041, 0.044 s**, in
that order. This probes the manually good range and the intermediate values
before the timing-based optimum.

With PLA in physical T1 (UI Tool 2), the tool picked and X/Y homed:

```gcode
M574 S1 T215 F6 L1.5 C8 H D I
```

Use this as a manual console command, not a standalone print. The standalone
USB diagnostic file supplies homing, tool selection, preheating and shutdown.
As with `B`, `H` requires `I` and cannot be combined with `N`, `P` or `Q`.
`B` and `H` are mutually exclusive; the original ABBA sequence remains available.
The entire six-value sequence uses one cleaner entry, prime and final cleanup.

Flow, temperature, cycles, settling and logging match the ABBA experiment.
The curves are normalized,
averaged 10 ms bins. Like ABBA, this scan neither fits nor stores a PA result
and preserves the previous active PA configuration and stored results.
This ascending scan does not independently remove trial-order effects;
use the ABBA results and repeat measurements when interpreting its curves.

Startup uses twice as many measurement patterns as the original port, with
additional time and filament depending on the requested flow. At the same flow,
measurement time and pattern extrusion are approximately doubled.
For 1.75 mm filament, 8 mm/s is approximately 19.2 mm^3/s; only request
flow supported by the material and nozzle at the calibration temperature.
This is additional calibration work, not a faster toolchange.
The existing lock/unlock mechanics, global E speed/acceleration settings, and
the 500 mm/s transit changes are not altered. The calibration temporarily changes
PA for its measurement and restores the previous PA configuration afterwards,
until a subsequent `M573 R` applies the result.

Progress, successful values, and failure reasons appear on screen; diagnostics
are logged under `PressureAdvanceCalib`. A failed measurement clears that tool's
result and does not stop the print; its filament-profile PA remains the fallback.

This is experimental and requires printer validation. The fork reports limited
testing and roughly 10-15% lower measured values immediately after heating than
after the nozzle has stabilized. Compare printed quality with the existing
profile PA before relying on the result. The nozzle must not touch silicone or
other material during measurement.

For a controlled manual test with a picked tool and homed X/Y:

```gcode
M574 T215 F1.6 I ; immediate calibration, even with automatic calibration disabled
M573            ; report the stored result
```

For an explicit comparison between the original and higher-flow measurement:

```gcode
M574 T215 F2 L0.5 N4 I ; original flow and point count, but still the new 5 ms tolerance
M573
M574 T215 F6 L1.5 N8 I ; earlier 1.5/6 mm/s comparison
M573
```

Save each result and diagnostic log before the next run replaces it. These are
manual console commands, not a complete standalone print or filament-start script.
Existing startup requests before `G427` need no changes; `M573 R` remains
in filament G-code after `M572`.

The immediate operation enters the cleaner, calibrates, purges/cleans and exits;
it restores the previous heater target. It does not automatically apply the
measured PA. Enable automatic PA and use `M573 R` to apply it.

## Waveform-based automatic selection (experimental)

For ordinary automatic requests and immediate adaptive runs, the firmware
collects normalized response curves even without `D`. For each tested K it
computes the RMS distance from the settled target (1.0) separately on rising
and falling curves, in the four 10 ms bins labelled +10, +20, +30 and +40 ms.
The larger directional RMS is the candidate's error. After the existing
lag-fit quality checks pass, the measured candidate with the lowest error is
stored instead of the interpolated zero-lag K. Both values are logged.
Incomplete scoring bins fail the measurement; ordinary profile fallback
still applies. `D` controls verbose curve logging, not the choice of score.

The first three adaptive trials still estimate timing; for a positive third
probe the remaining default trials sample 80%, 90%, 65%, 85% and 95% of
that probe (bounded by the PA ceiling). These are probe locations, not a
correction applied to the answer. `N5` stops after the 80% and 90% probes;
On trial 6, if the highest K tested so far leads on waveform score, the search
tries 10% above that K instead of the 65% probe, capped at the PA ceiling.
With a leader bracketed by two nonzero tested K values, trial 6 refines the
side whose adjacent K had lower RMS. It bisects the gap up to the nearest
tested or still-scheduled probe on that side. At the lowest nonzero K or the
upper ceiling the 65% fallback is retained. The log
flags a final winner with no higher tested neighbor. `B`/`H` are
diagnostic-only and explicit `P`/`Q` scans retain their old fitted result.
Use `M573 R` after `M572` to print with the new automatic result; a later
`M900 K` or `M572 S` overrides it. This score measures force, not deposited
line width; validate on a print, particularly on untested materials.

## Printer display

During a trial the screen shows the physical tool (one-based), trial number
and tested K. For a waveform search, **Best so far** is the lowest-error K
from the completed trials, not a confirmed result. It appears from trial 3
onward, after both the zero-PA baseline and the first nonzero K have been scored.
A successful fit displays
**Selected PA** to four decimal places; failures display the reason instead.
During the print, **Tune > Auto PA results** shows the stored selection per
physical tool (`-` means no result). For an automatic selection, the row also
shows the measured mean rising/falling lag of the winning trial in milliseconds
(positive = force responded late, negative = early) and its RMS force error.
A fitted `P`/`Q` scan shows PA alone, since the fitted value need not have been
tested. These are calibration results, not live PA readbacks:
a later `M572` or `M900` can change active PA. Diagnostic-only scans do not
replace a selection. The display introduces no extra dwell.

## Host validation

```sh
python3 utils/build_tests.py pressure_advance_estimator_tests parking_coreone_tests parking_other_tests parking_debug_tests --jobs 2
build/tests/tests/unit/feature/pressure_advance_calibration/pressure_advance_estimator_tests
ctest --test-dir build/tests -L '^parking$' --output-on-failure
```

Estimator tests cover synthetic force signals, motion deviations, missing
samples, timing wraparound and invalid fits. They do not validate physical
load-cell behavior, nozzle clearance or calibration accuracy.

### Checking filament changes on the printer

1. With results saved for two loaded tools, dock and re-pick each tool.
   `M573` should still report both results.
2. Change one spool to another of the **same material** using the filament
   change menu. Only that physical tool's result should disappear, and it
   should stay absent after a restart.
3. With the side sensors enabled, remove filament from a parked tool while
   another is picked. The parked tool's result should disappear, not the
   picked tool's. On a runout with SpoolJoin, only the exhausted tool loses
   its result; the already-loaded replacement tool keeps its own.

A spool exchanged while the printer is off without an intervening observation
of an empty slot cannot be distinguished by a presence sensor. Use the filament
change flow or recalibrate after such a swap.
