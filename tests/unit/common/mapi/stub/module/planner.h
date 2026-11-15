#pragma once

struct TestPlannerSettings {
    float travel_acceleration = 7000;
    float acceleration = 3000;
    float retract_acceleration = 2500;
};

struct TestPlanner {
    TestPlannerSettings user_settings;
    float max_printed_z = 0;
    float xy_speed_limit = 500;
    float xy_acceleration_limit = 10000;
    bool stopped = false;
    bool leveling_active = false;

    void apply_settings(const TestPlannerSettings &settings) { user_settings = settings; }
    void synchronize() {}
    bool draining() const { return stopped; }
};

extern TestPlanner planner;
