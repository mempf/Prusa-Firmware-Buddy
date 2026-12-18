; OrcaSlicer Prusa CORE One INDX shared 4T/8T preset (machine_start_gcode).
; Source: https://github.com/OrcaSlicer/OrcaSlicer/blob/73b509bae6e2c43388be1c17ec69117b35bbc3fa/resources/profiles/Prusa/machine/fdm_machine_common_coreone_indx.json
; License: GNU AGPL v3 (https://github.com/OrcaSlicer/OrcaSlicer/blob/73b509bae6e2c43388be1c17ec69117b35bbc3fa/LICENSE.txt).
; Modified for mempf firmware: 500 mm/s travel request, M204 P7000 T10000
; before staging, and M204 T10000 before bucket exit.

{
global retract_toolchange = 8;
global tool_init = (0,0,0,0,0,0,0,0);
global used_tools = 0 ;
global low_temp_types = "PLA|PVA|BVOH|FLEX|TPU|TPE|PVB";
}

; number of used tools
{if is_extruder_used[0]}{used_tools = used_tools + 1}{endif}
{if is_extruder_used[1]}{used_tools = used_tools + 1}{endif}
{if is_extruder_used[2]}{used_tools = used_tools + 1}{endif}
{if is_extruder_used[3]}{used_tools = used_tools + 1}{endif}
{if is_extruder_used[4]}{used_tools = used_tools + 1}{endif}
{if is_extruder_used[5]}{used_tools = used_tools + 1}{endif}
{if is_extruder_used[6]}{used_tools = used_tools + 1}{endif}
{if is_extruder_used[7]}{used_tools = used_tools + 1}{endif}

{local probe_temp = "" + ((filament_notes[initial_tool]=~/.*MBL160.*/) ? 160 : (filament_notes[initial_tool]=~/.*HT_MBL10.*/) ? (nozzle_temperature_initial_layer[initial_tool] - 10) : (filament_type[initial_tool] == "PC" or filament_type[initial_tool] == "PA") ? (nozzle_temperature_initial_layer[initial_tool] - 55) : (filament_type[initial_tool] == "TPU") ? 170 : (filament_type[initial_tool]=~/.*PET.*/) ? 170 : 170) + "";}

M862.3 P "COREONEINDX" ; printer model check
M862.5 P2 ; g-code level check
M862.6 P"Input shaper" ; FW feature check
M862.6 P"INDX lock" ; FW feature check
M115 U6.9.0+16311

M591 S0 ; disable stuck detection

M555 X{(min(print_bed_max[0], first_layer_print_min[0] + 32) - 32)} Y{(max(0, first_layer_print_min[1]) - 4)} W{((min(print_bed_max[0], max(first_layer_print_min[0] + 32, first_layer_print_max[0])))) - ((min(print_bed_max[0], first_layer_print_min[0] + 32) - 32))} H{((first_layer_print_max[1])) - ((max(0, first_layer_print_min[1]) - 4))}

; inform about nozzle diameter
{if (is_extruder_used[0])}M862.1 T0 P{nozzle_diameter[0]} A{((required_nozzle_HRC[0] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}
{if (is_extruder_used[1])}M862.1 T1 P{nozzle_diameter[1]} A{((required_nozzle_HRC[1] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}
{if (is_extruder_used[2])}M862.1 T2 P{nozzle_diameter[2]} A{((required_nozzle_HRC[2] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}
{if (is_extruder_used[3])}M862.1 T3 P{nozzle_diameter[3]} A{((required_nozzle_HRC[3] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}
{if (is_extruder_used[4])}M862.1 T4 P{nozzle_diameter[4]} A{((required_nozzle_HRC[4] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}
{if (is_extruder_used[5])}M862.1 T5 P{nozzle_diameter[5]} A{((required_nozzle_HRC[5] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}
{if (is_extruder_used[6])}M862.1 T6 P{nozzle_diameter[6]} A{((required_nozzle_HRC[6] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}
{if (is_extruder_used[7])}M862.1 T7 P{nozzle_diameter[7]} A{((required_nozzle_HRC[7] > 0) ? 1 : 0)} F{(true ? 1 : 0)}{endif}

G90 ; use absolute coordinates
M83 ; extruder relative mode

M140 S{first_layer_bed_temperature[initial_tool]} ; set bed temp

{if chamber_minimal_temperature[initial_tool] == 0}
  M141 S{chamber_temperature[initial_tool]} ; set nominal chamber temp
{endif}

; Home XY
G28 XY

; Pick tool for Z homing
{if is_extruder_used[0]}T0 S1 L2 D0
{elsif is_extruder_used[1]}T1 S1 L2 D0
{elsif is_extruder_used[2]}T2 S1 L2 D0
{elsif is_extruder_used[3]}T3 S1 L2 D0
{elsif is_extruder_used[4]}T4 S1 L2 D0
{elsif is_extruder_used[5]}T5 S1 L2 D0
{elsif is_extruder_used[6]}T6 S1 L2 D0
{elsif is_extruder_used[7]}T7 S1 L2 D0
{endif}

M104 S120

; Home Z
G28 Z

G0 Z40 F10000
M190 R{first_layer_bed_temperature[initial_tool]} ; wait for bed temp
; try picking tools used in print
G1 F10000

{local perimeter_flow_rate = 1.0 * (outer_wall_speed > 0 ? outer_wall_speed : (inner_wall_speed > 0 ? inner_wall_speed : 100)) * (layer_height * (outer_wall_line_width - layer_height) + 3.14159 * (layer_height/2) * (layer_height/2))}

{if (is_extruder_used[0] and filament_type[0] != "TPU")}M574 S0 V35 T{nozzle_temperature[0]} F{ (filament_max_volumetric_speed[0] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[0]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[0] * filament_diameter[0]) }{endif}
{if (is_extruder_used[1] and filament_type[1] != "TPU")}M574 S1 V35 T{nozzle_temperature[1]} F{ (filament_max_volumetric_speed[1] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[1]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[1] * filament_diameter[1]) }{endif}
{if (is_extruder_used[2] and filament_type[2] != "TPU")}M574 S2 V35 T{nozzle_temperature[2]} F{ (filament_max_volumetric_speed[2] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[2]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[2] * filament_diameter[2]) }{endif}
{if (is_extruder_used[3] and filament_type[3] != "TPU")}M574 S3 V35 T{nozzle_temperature[3]} F{ (filament_max_volumetric_speed[3] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[3]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[3] * filament_diameter[3]) }{endif}
{if (is_extruder_used[4] and filament_type[4] != "TPU")}M574 S4 V35 T{nozzle_temperature[4]} F{ (filament_max_volumetric_speed[4] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[4]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[4] * filament_diameter[4]) }{endif}
{if (is_extruder_used[5] and filament_type[5] != "TPU")}M574 S5 V35 T{nozzle_temperature[5]} F{ (filament_max_volumetric_speed[5] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[5]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[5] * filament_diameter[5]) }{endif}
{if (is_extruder_used[6] and filament_type[6] != "TPU")}M574 S6 V35 T{nozzle_temperature[6]} F{ (filament_max_volumetric_speed[6] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[6]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[6] * filament_diameter[6]) }{endif}
{if (is_extruder_used[7] and filament_type[7] != "TPU")}M574 S7 V35 T{nozzle_temperature[7]} F{ (filament_max_volumetric_speed[7] > 0 ? min(perimeter_flow_rate, filament_max_volumetric_speed[7]) : perimeter_flow_rate ) / (3.14159 / 4 * filament_diameter[7] * filament_diameter[7]) }{endif}

G427 R2 P3 ; Calibrate all used and mapped tools

T{initial_tool} S1 L0 D0

{if chamber_minimal_temperature[initial_tool] != 0}
  ; Min chamber temp section
  M104 S0
  M140 S115 ; set bed temp for chamber heating
  G1 Z10 F720 ; set bed position
  G1 X242 Y0 F4800 ; set print head position
  M191 S{chamber_minimal_temperature[initial_tool]} ; wait for minimal chamber temp
  M141 S{chamber_temperature[initial_tool]} ; set nominal chamber temp
  M140 S{first_layer_bed_temperature[initial_tool]} ; set bed temp
{endif}

{if first_layer_bed_temperature[initial_tool] <= 60}M106 S70{endif}
G0 Z40 F10000
M104 S{if (idle_temperature[initial_tool] == 0)}100{else}{idle_temperature[initial_tool]}{endif}
M190 R{first_layer_bed_temperature[initial_tool]} ; wait for bed temp
M107

G29 G ; absorb heat

M109 S{probe_temp} ; wait for temp

;
; MBL
;
M84 E ; turn off E motor
G29 P1 ; invalidate mbl & probe print area
;G29 P1 X150 Y0 W100 H20 C ; probe near purge place
G29 P3.2 ; interpolate mbl probes
G29 P3.13 ; extrapolate mbl outside probe area
G29 A ; activate mbl

G0 Z1 ; add Z clearance

M569 S0 E ; set spreadcycle mode for extruder
G92 E0 ; reset extruder position

;-------Clean and prime initial tool------
{
local speed_tc = min(travel_speed, 500.0) * 60;
local deretract_length = 1.6;
local target_temp = nozzle_temperature_initial_layer[initial_tool];
local eject_temp = max(160,target_temp - 60);
local filament_area = 3.14 * filament_diameter[initial_tool] * filament_diameter[initial_tool] / 4.0;
local purge_mm = 12 / filament_area;
local purge_speed_fast = 60.0 * min(6,max(1.5,0.6*filament_max_volumetric_speed[initial_tool]/filament_area));
local purge_speed_slow = 60.0 * min(3,max(1.5,0.3*filament_max_volumetric_speed[initial_tool]/filament_area));
local tc_deretract_speed = 60.0 * min(20,max(5,deretraction_speed[initial_tool]));
}

{if (filament_flush_volumetric_speed[initial_tool] / filament_area) > 0}
  {purge_speed_fast = 60.0 * min(10,max(1,(filament_flush_volumetric_speed[initial_tool] / filament_area)))}
  {purge_speed_slow = 60.0 * min(10,max(1,(filament_flush_volumetric_speed[initial_tool] / filament_area) / 2))}
{endif}

{if filament_type[initial_tool]=="TPU"}
  {tc_deretract_speed = 60*10}
{endif}

M83

G1 F{speed_tc}

M204 P7000 T10000

M104 S{eject_temp+15}

G12 S90 ; enter cleaner

M109 C{eject_temp} ; Skip residency

M104 S{target_temp + 5}

G12 S30 ; eject poop

M106 S{255 / 100 * fan_max_speed[initial_tool]}

M906 P1 ; Set extruder current

M109 C{target_temp}

M104 S{target_temp}

G1 E{deretract_length} F{tc_deretract_speed}

G91 ; use relative coordinates
M83 ; extruder relative mode
M572 S0.0 ; Disable PressureAdvance

;FLUSH_START
G1 X-0.2 E{0.15 * purge_mm} F{0.20 / (0.15 * purge_mm) * purge_speed_slow}
G1 X0.40 E{0.30 * purge_mm} F{0.40 / (0.30 * purge_mm) * purge_speed_slow}
G1 Y-0.5 E{0.10 * purge_mm} F{0.50 / (0.10 * purge_mm) * purge_speed_slow}
G1 Y-0.5 E{0.10 * purge_mm} F{0.50 / (0.10 * purge_mm) * purge_speed_fast}
G1 X-0.4 E{0.20 * purge_mm} F{0.40 / (0.20 * purge_mm) * purge_speed_fast}
G1 Y1.00 E{0.18 * purge_mm} F{1.00 / (0.18 * purge_mm) * purge_speed_fast}
G1 X0.20 E{0.05 * purge_mm} F{0.20 / (0.05 * purge_mm) * purge_speed_fast}
G1 Y0.20 E{0.02 * purge_mm} F{0.20 / (0.02 * purge_mm) * purge_speed_slow}
;FLUSH_END

M400
M906 P0 ; Revert extruder current

G1 Y0 E-{retraction_length[initial_tool] + 0.04} F{retraction_speed[initial_tool] * 60}
{e_retracted[initial_tool] = retraction_length[initial_tool] + retract_restart_extra_toolchange[initial_tool]}

G1 Y5 F{speed_tc}

{tool_init[initial_tool] = 1}
G90 ; use absolute coordinates
M83 ; extruder relative mode
M204 T10000
G12 S91 ; Exit cleaning station
G0 Z1.2 ; Lift
G4 S0
M221 S100 ; set flow to 100%
