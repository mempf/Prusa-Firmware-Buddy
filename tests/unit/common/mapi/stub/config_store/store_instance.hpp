#pragma once
struct TestOffset {
    float get() const { return 0; }
};
struct TestStore {
    TestOffset nozzle_cleaner_x_origin_offset;
    TestOffset nozzle_cleaner_y_origin_offset;
};
inline TestStore &config_store() {
    static TestStore store;
    return store;
}
