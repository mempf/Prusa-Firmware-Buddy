#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <feature/nozzle_cleaner/include/nozzle_cleaner.hpp>

TEST_CASE("Only cleaner entry and exit can use the higher CoreOne speed ceiling", "[parking]") {
    using nozzle_cleaner::limit_coreone_cleaner_feedrate;
    using nozzle_cleaner::Sequence;

    for (auto sequence : { Sequence::enter_cleaner, Sequence::exit_cleaner }) {
        CHECK(std::min(500.f, limit_coreone_cleaner_feedrate(21000, 100, 0, sequence)) == 500);
        CHECK(limit_coreone_cleaner_feedrate(100, 100, 0, sequence) == 100);
    }
    for (auto sequence : { Sequence::clean, Sequence::quick_clean, Sequence::deep_clean,
             Sequence::purge_clean, Sequence::power_panic_purge, Sequence::eject_blob,
             Sequence::enter_cleaner_from_inside }) {
        CHECK(limit_coreone_cleaner_feedrate(21000, 100, 0, sequence) == 350);
    }
    CHECK(limit_coreone_cleaner_feedrate(21000, -100, 0, std::nullopt) == 350);
    CHECK(limit_coreone_cleaner_feedrate(21000, 0, -100, std::nullopt) == 350);
}

TEST_CASE("Cleaner sweep limits preserve diagonal motor speeds and E-only moves", "[parking]") {
    using nozzle_cleaner::limit_coreone_cleaner_feedrate;

    for (float dx : { -10.f, 10.f }) {
        for (float dy : { -10.f, 10.f }) {
            const float feedrate = limit_coreone_cleaner_feedrate(21000, dx, dy, std::nullopt);
            CHECK(feedrate == Catch::Approx(350.f / std::sqrt(2.f)));
            CHECK(feedrate * (std::abs(dx) + std::abs(dy)) / std::hypot(dx, dy) == Catch::Approx(350.f));
        }
    }
    CHECK(limit_coreone_cleaner_feedrate(100, 10, 10, std::nullopt) == 100);
    CHECK(limit_coreone_cleaner_feedrate(25, 0, 0, std::nullopt) == 25);
}
