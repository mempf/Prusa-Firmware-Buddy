; OrcaSlicer Prusa CORE One INDX shared 4T/8T preset (change_filament_gcode).
; Source: https://github.com/OrcaSlicer/OrcaSlicer/blob/73b509bae6e2c43388be1c17ec69117b35bbc3fa/resources/profiles/Prusa/machine/fdm_machine_common_coreone_indx.json
; License: GNU AGPL v3 (https://github.com/OrcaSlicer/OrcaSlicer/blob/73b509bae6e2c43388be1c17ec69117b35bbc3fa/LICENSE.txt).
; Modified for mempf firmware on 2026-12-16: 500 mm/s travel request,
; M204 P7000 T10000 before staging and M204 T10000 before bucket exit.

{if not (layer_num < 0 )}
  {
  local speed_tc = min(travel_speed, 500.0) * 60;
  local deretract_length = 1.0 * retract_toolchange + retraction_length[next_extruder];
  local target_temp = nozzle_temperature[next_extruder];
  local eject_temp = max(160,target_temp - 60);
  local filament_area = 3.14 * filament_diameter[next_extruder] * filament_diameter[next_extruder] / 4.0;
  local purge_mm = max(3.0, filament_minimal_purge_on_wipe_tower[next_extruder] * 1.0 / filament_area);
  local purge_speed_fast = 60.0 * min(6,max(1.5,0.6*filament_max_volumetric_speed[next_extruder]/filament_area));
  local purge_speed_slow = 60.0 * min(3,max(1.5,0.3*filament_max_volumetric_speed[next_extruder]/filament_area));
  local tc_retract_speed = 60.0 * min(30,max(10,retraction_speed[current_extruder]));
  local tc_deretract_speed = 60.0 * min(20,max(5,deretraction_speed[next_extruder]));
  }

  {if filament_minimal_purge_on_wipe_tower[next_extruder] == 0}
    {purge_mm = 5.0}
  {endif}


  {if (filament_flush_volumetric_speed[next_extruder] / filament_area) > 0}
    {purge_speed_fast = 60.0 * min(10,max(1,(filament_flush_volumetric_speed[next_extruder] / filament_area)))}
    {purge_speed_slow = 60.0 * min(10,max(1,(filament_flush_volumetric_speed[next_extruder] / filament_area) / 2))}
  {endif}

  {if filament_type[current_extruder]=="TPU"}
    {tc_retract_speed = 60*15}
  {endif}

  {if filament_type[next_extruder]=="TPU"}
    {tc_deretract_speed = 60*10}
  {endif}

  {if !is_nil(filament_retract_length_toolchange[next_extruder])}
    {deretract_length = retract_toolchange + filament_retract_length_toolchange[next_extruder]}
  {endif}

  {if tool_init[next_extruder] == 0}
    {deretract_length = 1.6}
  {endif}

  {if layer_z <= (initial_layer_print_height + 0.0001)}
    {target_temp = nozzle_temperature_initial_layer[next_extruder]}
  {endif}

  ; Change Tool[previous_extruder] -> Tool[next_extruder] (layer [layer_num])
  M83

  {if e_retracted[current_extruder] < retraction_length[current_extruder]}
    G1 E-{retraction_length[current_extruder] - e_retracted[current_extruder]} F{retraction_speed[current_extruder] * 60}
    {e_retracted[current_extruder] = retraction_length[current_extruder]}
  {endif}

  G1 F{speed_tc}
  M204 P7000 T10000

  G27 W3 Z{z_hop[current_extruder]} P2 R{retract_toolchange} V{tc_retract_speed/60} A{travel_slope[current_extruder]}
  P0 S1 L0 D0


  T{next_extruder} S1 L0 D0

  M104 S{eject_temp+15}

  G12 S90 ; enter cleaner

  G0 Z{layer_z + 0.8} ; Lift

  M109 C{eject_temp} ; Skip residency

  M104 S{target_temp + 5}

  {if ((enable_prime_tower == false) or (tool_init[next_extruder] == 0))}
  ;-------Purge Station specific Gcode Start-----

    {if tool_init[next_extruder] == 1}
      ; INDX final lock extrusion
      G1 E1.6 F{20 * 60} ; Final lock tool
      ; End final lock extrusion
    {endif}

    G12 S30 ; eject poop

    M106 S{255 / 100 * fan_max_speed[next_extruder]}

    M906 P1 ; Set extruder current

    M109 C{target_temp}
    M104 S{target_temp}

    G1 E{deretract_length} F{tc_deretract_speed}

    G91 ; use relative coordinates
    M83 ; extruder relative mode
    M572 S0.0 ; Disable PressureAdvance

    ;FLUSH_START
    G1 X-0.2  E{0}                F{1200}
    G1 X0.40  E{0.15 * purge_mm}  F{0.40 / (0.15 * purge_mm) * purge_speed_slow}
    G1 Y-1.20 E{0.35 * purge_mm}  F{1.20 / (0.35 * purge_mm) * purge_speed_fast}
    G1 X-0.4  E{0.20 * purge_mm}  F{0.40 / (0.20 * purge_mm) * purge_speed_fast}
    G1 Y1.20  E{0.25 * purge_mm}  F{1.20 / (0.25 * purge_mm) * purge_speed_fast}
    G1 X0.20  E{0.05 * purge_mm}  F{0.20 / (0.05 * purge_mm) * purge_speed_fast}
    ;FLUSH_END

    M400
    M906 P0 ; Revert extruder current

    ; RETRACT AFTER TOOLCHANGE START
    G1 Y0 E-{retraction_length[next_extruder] + 0.04} F{retraction_speed[next_extruder] * 60}

    {e_retracted[next_extruder] = retraction_length[next_extruder] + retract_restart_extra_toolchange[next_extruder]}
    ; RETRACT AFTER TOOLCHANGE END

    G1 Y5 F{speed_tc}

  ;-------Purge Station specific Gcode End-----




  {else}
  ;-------Wipe Tower specific Gcode Start-----

    G1 E2.0 F{retraction_speed[current_extruder] * 60}

    G750 Y85 F21000 A
    G750 Y93 F21000 A
    G750 Y82 F21000 A
    G750 Y98.5 F21000 A
    G750 Y75 F21000 A
    G750 Y98.5 F21000 A

    M109 C{target_temp}
    M104 S{target_temp}

    G1 E{deretract_length-2.0-retraction_length[next_extruder]+1.2} F{tc_deretract_speed}
    {e_retracted[next_extruder] = retraction_length[next_extruder]}
    G1 F{speed_tc} ;revert travel speed

  ;-------Wipe Tower specific Gcode End-----
  {endif}

  {tool_init[next_extruder] = 1}

  G90 ; use absolute coordinates
  M83 ; extruder relative mode
  M204 T10000
  G12 S91 ; Exit cleaning station
  G0 Z{layer_z + 1.0} ; Lift
  G4 S0
{else}
  T{next_extruder} S1 L0 D0
{endif}
