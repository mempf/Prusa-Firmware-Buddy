#pragma once
struct TestHomeArgs {
    bool only_if_needed;
    float z_raise;
    bool precise;
};
struct GcodeSuite {
    static bool G28_no_parser(bool, bool, bool, const TestHomeArgs &) { return true; }
};
