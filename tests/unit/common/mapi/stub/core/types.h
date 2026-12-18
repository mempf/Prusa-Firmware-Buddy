#pragma once

#include <algorithm>
#include <cstdint>
#include <variant>
#include <core/vector.hpp>
#include <utils/variant_utils.hpp>

struct PositionTag;
using xy_pos_t = Vector<float, PositionTag, 2>;
using xyz_pos_t = Vector<float, PositionTag, 3>;
using xyze_pos_t = Vector<float, PositionTag, 4>;
using xyz_bool_t = Vector<bool, PositionTag, 3>;
using feedRate_t = float;

enum AxisEnum { X_AXIS,
    Y_AXIS,
    Z_AXIS };
enum class AxisHomeLevel { imprecise };

#define PRINTER_IS_PRUSA_COREONE()         TEST_COREONE
#define PRINTER_IS_PRUSA_iX()              0
#define Z_MIN_POS                          0.f
#define Z_MAX_POS                          275.f
#define Z_TRAVEL_SHORTFALL_MAX_MM           5.f
#define Y_MAX_POS                          206.5f
#define Z_HAND_ACCESS_POS                  (Z_MAX_POS - 50.f)
#define Z_NOZZLE_PARK_RISE                 2.f
#define Z_NOZZLE_PARK_POINT                2.f
#define X_NOZZLE_PARK_POINT                260.f
#define Y_NOZZLE_PARK_POINT                154.f
#define X_WASTEBIN_POINT                   260.f
#define Y_WASTEBIN_POINT                   149.f
#define X_WASTEBIN_SAFE_POINT              250.f
#define Y_WASTEBIN_SAFE_POINT              55.f
#define Y_BRUSH_AVOID_POINT                164.f
#define Y_DOCK_PARKING_MIN_SAFE_POS        1.f
#define X_AXIS_LOAD_POS                    260.f
#define Y_AXIS_LOAD_POS                    154.f
#define Z_AXIS_LOAD_POS                    2.f
#define X_AXIS_UNLOAD_POS                  260.f
#define Y_AXIS_UNLOAD_POS                  149.f
#define Z_AXIS_UNLOAD_POS                  2.f
#define XYZ_LOADCELL_SELFTEST_POINT        100.f, 100.f, 10.f
#define XYZ_NOZZLE_PARK_POINT_M600         260.f, 149.f, 2.f
#define Z_NOZZLE_PARK_RISE_M600            2.f
#define XYZ_NOZZLE_CLEANINIG_FAILED_POINT  260.f, 149.f, 10.f
#define XYZ_NOZZLE_PARK_POINT_ON_PRINT_END 260.f, 149.f, 20.f
#ifdef _DEBUG
    #define NOZZLE_PARK_XY_FEEDRATE 100.f
#else
    #define NOZZLE_PARK_XY_FEEDRATE 300.f
#endif
#define NOZZLE_PARK_Z_FEEDRATE     5.f
#define HOMING_FEEDRATE_INVERTED_Z 19.f
