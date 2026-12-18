# INDX toolchange free travel

Pass both stock `utils/build.py` flags when branding a release. For example,
`--version-suffix=-mempf.2+17098 --version-suffix-short=-mpf.2` gives the
splash screen, Version Info, `M115`, and PrusaLink `9.2.0-mempf.2+17098`.
The home screen and BBF header use `9.2.0-mpf.2`. Use the actual build number
in the full suffix; the short prerelease must fit in five bytes. Omitting both
flags leaves the stock local-build naming in place.
Following [hyiger's Connect change](https://github.com/hyiger/Prusa-Firmware-Buddy/commit/28f7e424e8d4a5460d315af5f92d83278c182714),
Connect printer info and the outgoing `User-Agent-Version`
header use the upstream numeric version (`9.2.0`) for file-transfer compatibility.

The optional [automatic pressure-advance port](./indx_automatic_pressure_advance.md)
is separate from these motion changes. It is off by default and adds calibration
extrusions during startup when enabled.

This experimental CORE One INDX release build requests **500 mm/s** for eligible toolchange free
travel, instead of the usual 300 mm/s parking speed. This is a requested speed,
not a guaranteed achieved speed or a hardware-validated toolchange-time saving.
Its normal-mode XY hardware ceiling is raised from 350 to 500 mm/s; the
10000 mm/s^2 acceleration ceiling, startup feedrate limits, and silent-mode limits
are unchanged. Non-INDX CORE One and debug builds retain their original ceilings.

The CoreXY limit applies to `abs(vx) + abs(vy)`, so a 45-degree diagonal is
limited to about 354 mm/s along its path at the new 500 mm/s motor-speed budget.

Only a `T` command selecting a physical tool during active printing can opt in
to fast park and pickup staging, and only if XY is already precisely homed.
If parking fails, both the retry and the subsequent pickup use the stock
staging feedrate. Pickup retries also use stock staging. Homing, calibration,
filament service, print-end docking, recovery (including crash replay), `G27 W3`,
and the post-change XY return do not opt in.

Only the final logical-XY traverse can use the profile. Retraction and Z-ramp
segments keep their original segmentation, speeds, and accelerations. Dock
clearance and cleaner-avoidance moves are not tuned, and final traverses into or
within the cleaner's side area are excluded.

Bed-leveled logical-XY traverses are eligible too: mesh compensation remains
enabled, so physical Z can follow the mesh faster when XY travels faster.
Normal planner axis limits remain enforced. Explicit Z lifts/ramps and retraction
are still excluded.

The firmware changes alone make **no changes** to:

- E speeds, acceleration settings, currents, steps/mm, or lock/unlock distances;
- explicit Z lift/ramp settings and Z limits, the 100 mm/s dock engagement/exit
  moves, or reliability dwells;
- nozzle verification, homing, crash detection, or failure handling;
- bucket purge amounts, blob-ejection acceleration, cleaner macro G-code, or
  wipe-tower G-code.

## Bucket transit and slicer settings

Only pure-XY `G750` moves executed inside `G12 S90`/`G12 S91` entry/exit sequences
during active printing can use the raised ceiling. Other `G750` moves, including
inline wipe-tower sweeps, blob ejection, and repositioning when already inside the bin, retain the
original 350 mm/s CoreXY motor-speed budget, including its diagonal reduction.
Combined XY/E cleaner moves retain that original budget even during entry/exit.
No new public G-code flag is needed. USB entry/exit macro overrides are also
classified as transit; review them before testing if they contain cleaning moves.

Lower active user limits still apply. Existing G-code with `M203 X350 Y350`
cannot reach 500. In a separate experimental PrusaSlicer profile, set normal X/Y
maximum feedrates to 500 and the desired travel speed to at most 500, then
re-slice and check for `M203 X500 Y500`. Stock start/toolchange templates may
contain `min(travel_speed, 350.0)`; change that speed clamp to 500.0 to allow
their ordinary G1 travel requests above 350. G750 feedrates use mm/s directly,
unlike ordinary G0/G1 F values; leave existing cleaner F values unchanged.

This global ceiling also permits faster ordinary printing/travel when requested
by G-code. Acceleration remains G-code-controlled. Keep it unchanged relative to
the working 350 mm/s baseline for the first speed comparison.

## Travel acceleration

The firmware does not override the active travel acceleration. The faster slicer profile uses
`M204 P7000 T10000`: 7000 mm/s^2 print and 10000 mm/s^2 travel acceleration,
without changing retract acceleration.

Normal planner limit enforcement stays enabled: lower user axis limits and
silent-mode limits still apply. The test planner models those limits; a passing
host test does not validate step generation or mechanical reliability.

Compare matching near/far tool changes against the working 350 mm/s build with
unchanged acceleration. Record actual free-travel and total
toolchange times separately, along with any skipped steps, position changes,
nozzle-presence errors, or retries. Do not select a permanent higher acceleration
without hardware results.

## Slicer toolchange settings

Use the toolchange G-code from the matching stock INDX printer preset.
To retain the faster profile, use the 500 mm/s `speed_tc` clamp above,
`M204 P7000 T10000` before toolchange staging, and `M204 T10000` before
cleaner exit. Leave the stock heating, extrusion, and cleaner commands in place.

For the CORE One INDX PrusaSlicer **2.5.20** bundle, copy the
[start G-code](./indx_prusaslicer_start_2.5.20.gcode) and
[toolchange G-code](./indx_prusaslicer_toolchange_2.5.20.gcode) into the
matching fields under **Printer Settings → Custom G-code** in a copy of the
preset. These modified Prusa templates retain stock Auto PA startup requests
and the 2.5.20 pre-layer priming fix. The
[toolchange patch](./indx_prusaslicer_toolchange_2.5.20.patch) shows the changes
relative to stock. Set the normal-mode X/Y machine limits separately as
described above.

For OrcaSlicer's CORE One INDX 4T or 8T HF 0.4 preset, copy the
[start G-code](./indx_orcaslicer_start.gcode) and
[toolchange G-code](./indx_orcaslicer_toolchange.gcode) into **Machine start
G-code** and **Change filament G-code**, respectively, in a copy of the preset.
These are based on OrcaSlicer `main` at `73b509bae`; they retain Orca's stock
priming logic, Auto PA startup requests, and bucket cleaning. Set normal X/Y
machine limits separately as described above.

Re-slice a multi-tool job and inspect
a repeated-use tower change: `G12 S90` should enter the cleaner, the `G750`
wipes should run there, and `G12 S91` should exit before tower priming.
Already-sliced jobs will not change. No firmware reflash is required.

## Focused tests

```sh
python3 utils/build_tests.py parking_coreone_tests parking_other_tests parking_debug_tests --jobs 2
ctest --test-dir build/tests -L '^parking$' --output-on-failure
```

These compile the real parking executor with a small planner/motion fixture.
They compare protected segments against default parking behavior, check
COREONE/release gating with leveling enabled and disabled, and verify acceleration
restoration after interruption. Cleaner policy tests cover entry/exit versus
sweeps and diagonal motor-speed preservation. The fixture does not simulate
physical mesh compensation, step generation, or mechanical reliability.
