#include <catch2/catch_test_macros.hpp>
#include <mapi/parking.hpp>
#include <mapi/motion.hpp>
#include <Marlin/src/module/motion.h>
#include <module/planner.h>
#include <vector>

xyze_pos_t current_position;
TestHomeLevel axes_home_level;
TestPlanner planner;

namespace {
struct Move {
    xyze_pos_t from;
    xyze_pos_t to;
    float feedrate;
    float acceleration;
};
std::vector<Move> moves;

void reset() {
    current_position = { 100, 100, 10, 0 };
    axes_home_level.homed = true;
    planner = {};
    moves.clear();
}

mapi::ParkArgs tuned_args() {
    return { .xy_free_travel_feedrate = 500.f };
}
} // namespace

void prepare_move_to(const xyze_pos_t &to, float feedrate, const PrepareMoveHints &) {
    const bool xy = to.xy() != current_position.xy();
    const bool z = to.z != current_position.z;
    const bool e = to.e != current_position.e;
    if (!xy && !z && !e) {
        return;
    }
    const float acceleration = e ? (xy || z ? planner.user_settings.acceleration : planner.user_settings.retract_acceleration)
                                 : planner.user_settings.travel_acceleration;
    moves.push_back({ current_position, to, xy ? std::min(feedrate, planner.xy_speed_limit) : feedrate,
        xy ? std::min(acceleration, planner.xy_acceleration_limit) : acceleration });
    current_position = to;
}

uint8_t do_unhomed_z_move(float distance) {
    prepare_move_to(current_position.with_z(current_position.z + distance), HOMING_FEEDRATE_INVERTED_Z, {});
    return 0;
}

void mapi::extruder_move(float distance, float feedrate) {
    auto to = current_position;
    to.e += distance;
    prepare_move_to(to, feedrate, {});
}

TEST_CASE("Toolchange profile is restricted to COREONE INDX release", "[parking]") {
    reset();
    SECTION("Leveling disabled") {}
    SECTION("Leveling enabled") { planner.leveling_active = true; }
    const bool leveling_active = planner.leveling_active;
    const auto args = mapi::ParkArgs::for_toolchange();
    REQUIRE(mapi::park({ .x = 200.f }, args));
    REQUIRE(moves.size() == 1);
#if TEST_COREONE && !defined(_DEBUG)
    CHECK(moves[0].feedrate == 500);
#else
    CHECK(moves[0].feedrate == NOZZLE_PARK_XY_FEEDRATE);
#endif
    CHECK(moves[0].acceleration == 7000);
    CHECK(planner.leveling_active == leveling_active);
}

TEST_CASE("Pure XY tuning is scoped and respects planner caps", "[parking]") {
    reset();
    SECTION("Normal") {}
    SECTION("Lower user limits") {
        planner.xy_speed_limit = 200;
        planner.xy_acceleration_limit = 4000;
    }
    SECTION("Silent") {
        planner.xy_speed_limit = 140;
        planner.xy_acceleration_limit = 2500;
    }
    REQUIRE(mapi::park({ .x = 200.f }, tuned_args()));
    REQUIRE(moves.size() == 1);
    CHECK(moves[0].feedrate == std::min(500.f, planner.xy_speed_limit));
    CHECK(moves[0].acceleration == std::min(7000.f, planner.xy_acceleration_limit));
    CHECK(planner.user_settings.travel_acceleration == 7000);
    CHECK(planner.user_settings.acceleration == 3000);
    CHECK(planner.user_settings.retract_acceleration == 2500);
    moves.clear();
    REQUIRE(mapi::park({ .x = 100.f }));
    REQUIRE(moves.size() == 1);
    CHECK(moves[0].feedrate == std::min<float>(NOZZLE_PARK_XY_FEEDRATE, planner.xy_speed_limit));
    CHECK(moves[0].acceleration == std::min(7000.f, planner.xy_acceleration_limit));
}

TEST_CASE("Retraction and Z ramp segments retain their original dynamics", "[parking]") {
    reset();
    mapi::ParkArgs args;
    args.retract_distance_mm = 8;
    args.retract_fr_mm_s = 30.f;
    args.z_ramp_slope = 0.1f;
    const mapi::ParkingPosition target { .x = 200.f, .z = 15.f };
    REQUIRE(mapi::park(target, args));
    const auto baseline = moves;

    reset();
    args.xy_free_travel_feedrate = tuned_args().xy_free_travel_feedrate;
    REQUIRE(mapi::park(target, args));
    REQUIRE(moves.size() == baseline.size());
    bool saw_tuned = false;
    bool saw_protected = false;
    for (size_t i = 0; i < moves.size(); ++i) {
        CHECK(moves[i].from == baseline[i].from);
        CHECK(moves[i].to == baseline[i].to);
        if (moves[i].from.z != moves[i].to.z || moves[i].from.e != moves[i].to.e) {
            saw_protected = true;
            CHECK(moves[i].feedrate == baseline[i].feedrate);
            CHECK(moves[i].acceleration == baseline[i].acceleration);
        } else {
            saw_tuned = true;
            CHECK(moves[i].feedrate == 500);
            CHECK(moves[i].acceleration == baseline[i].acceleration);
        }
    }
    CHECK(saw_protected);
    CHECK(saw_tuned);
}

TEST_CASE("Dock clearance and cleaner moves retain original dynamics", "[parking]") {
    reset();
    mapi::ParkingPosition target { .x = 200.f };
    SECTION("Dock clearance") { current_position.y = -0.4f; }
    SECTION("Entering cleaner") {
        target.x = 260.f;
        target.y = 149.f;
    }
    SECTION("Leaving cleaner") { current_position = { 260, 149, 10, 0 }; }
    const auto start = current_position;
    REQUIRE(mapi::park(target));
    const auto baseline = moves;
    reset();
    current_position = start;
    REQUIRE(mapi::park(target, tuned_args()));
    REQUIRE(moves.size() == baseline.size());
    for (size_t i = 0; i < moves.size(); ++i) {
        CHECK(moves[i].to == baseline[i].to);
        if (i + 1 < moves.size() || moves[i].to.x > X_WASTEBIN_SAFE_POINT) {
            CHECK(moves[i].feedrate == baseline[i].feedrate);
            CHECK(moves[i].acceleration == baseline[i].acceleration);
        }
    }
}

TEST_CASE("A draining planner reports unsuccessful fast parking", "[parking]") {
    reset();
    planner.stopped = true;
    CHECK_FALSE(mapi::park({ .x = 200.f }, tuned_args()));
}

TEST_CASE("Z-only and E-only moves are not tuned", "[parking]") {
    reset();
    mapi::ParkingPosition target { .x = 200.f };
    mapi::ParkArgs args;
    SECTION("Z-only") {
        target.x = mapi::ParkingPosition::unchanged;
        target.z = 15.f;
    }
    SECTION("E-only") {
        target.x = mapi::ParkingPosition::unchanged;
        args.retract_distance_mm = 8;
    }
    REQUIRE(mapi::park(target, args));
    const auto baseline = moves;
    reset();
    args.xy_free_travel_feedrate = tuned_args().xy_free_travel_feedrate;
    REQUIRE(mapi::park(target, args));
    REQUIRE(moves.size() == baseline.size());
    for (size_t i = 0; i < moves.size(); ++i) {
        CHECK(moves[i].to == baseline[i].to);
        CHECK(moves[i].feedrate == baseline[i].feedrate);
        CHECK(moves[i].acceleration == baseline[i].acceleration);
    }
}
