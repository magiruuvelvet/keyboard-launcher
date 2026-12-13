#include "core/results.h"
#include "core/selection.h"
#include "core/types.h"
#include "test_results.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <string>
#include <vector>

namespace {

struct fixture final {
    std::vector<section> sections;
    std::vector<const section *> views;
    selection selected;

    explicit fixture(u32 count) : sections(count) {
        for (const section &s : this->sections) {
            this->views.push_back(&s);
        }
    }

    void update() {
        selection_update(&this->selected, this->views);
    }

    bool navigate(selection_move move, u32 columns = 3) {
        return selection_navigate(&this->selected, this->views, move, columns);
    }

    // "<instance>:<key>", or "none"
    std::string at() const {
        if (!this->selected.active) {
            return "none";
        }
        return fmt::format(
            "{}:{}", this->selected.instance, this->sections[this->selected.instance].items[this->selected.item].key);
    }
};

} // namespace

TEST_CASE("selection: automatic mode takes the first item and follows its position", "[selection]") {
    fixture f{4};
    f.update();
    CHECK(f.at() == "none");

    // diagnostics alone give nothing to select
    test_fill_section(&f.sections[1], "b", 0, 2);
    f.update();
    CHECK(f.at() == "none");

    test_fill_section(&f.sections[2], "c", 2);
    f.update();
    CHECK(f.at() == "2:c0");

    test_fill_section(&f.sections[1], "b", 1);
    f.update();
    CHECK(f.at() == "1:b0");
}

TEST_CASE("selection: tracking keeps the identity until it disappears", "[selection]") {
    fixture f{3};
    test_fill_section(&f.sections[2], "b", 3);
    f.update();
    REQUIRE(f.navigate(selection_move::down));
    CHECK(f.at() == "2:b1");

    test_fill_section(&f.sections[1], "a", 2);
    test_fill_section(&f.sections[2], "b", 1);
    f.update();
    CHECK(f.at() == "2:b1");

    // back in automatic mode, the selection follows the first position again
    results_reset(&f.sections[2], 0);
    f.update();
    CHECK(f.at() == "1:a0");
    test_fill_section(&f.sections[0], "z", 1);
    f.update();
    CHECK(f.at() == "0:z0");

    selection_reset(&f.selected);
    CHECK(f.at() == "none");
}

TEST_CASE("selection: list navigation crosses sections and skips diagnostics", "[selection]") {
    fixture f{4};
    test_fill_section(&f.sections[0], "a", 2, 1);
    test_fill_section(&f.sections[1], "b", 0, 1);
    test_fill_section(&f.sections[3], "d", 2, 1);
    f.update();

    CHECK(f.navigate(selection_move::up));
    CHECK(f.at() == "0:a0");
    CHECK(f.navigate(selection_move::down));
    CHECK(f.at() == "0:a1");
    CHECK(f.navigate(selection_move::down));
    CHECK(f.at() == "3:d0");
    CHECK(f.navigate(selection_move::down));
    CHECK(f.navigate(selection_move::down));
    CHECK(f.at() == "3:d1");

    CHECK(f.navigate(selection_move::up));
    CHECK(f.navigate(selection_move::up));
    CHECK(f.at() == "0:a1");

    // the text cursor owns left and right
    CHECK_FALSE(f.navigate(selection_move::left));
    CHECK_FALSE(f.navigate(selection_move::right));
    CHECK(f.at() == "0:a1");
}

TEST_CASE("selection: grid navigation", "[selection]") {
    // g0 g1 g2 / g3 g4 g5 / g6
    fixture f{3};
    test_fill_section(&f.sections[0], "a", 1);
    test_fill_section(&f.sections[1], "g", 7);
    test_fill_section(&f.sections[2], "c", 1);
    f.sections[1].layout = section_layout::grid;
    f.update();

    REQUIRE(selection_select(&f.selected, f.views, 1, 2));
    CHECK(f.navigate(selection_move::down));
    CHECK(f.at() == "1:g5");
    // the last row is shorter
    CHECK(f.navigate(selection_move::down));
    CHECK(f.at() == "1:g6");
    CHECK(f.navigate(selection_move::down));
    CHECK(f.at() == "2:c0");
    CHECK(f.navigate(selection_move::up));
    CHECK(f.at() == "1:g6");
    CHECK(f.navigate(selection_move::up));
    CHECK(f.at() == "1:g3");
    CHECK(f.navigate(selection_move::up));
    CHECK(f.at() == "1:g0");
    CHECK(f.navigate(selection_move::up));
    CHECK(f.at() == "0:a0");
    CHECK(f.navigate(selection_move::down));
    CHECK(f.at() == "1:g0");

    SECTION("left and right wrap rows but stay in the section") {
        CHECK(f.navigate(selection_move::left));
        CHECK(f.at() == "1:g0");
        REQUIRE(selection_select(&f.selected, f.views, 1, 2));
        CHECK(f.navigate(selection_move::right));
        CHECK(f.at() == "1:g3");
        CHECK(f.navigate(selection_move::left));
        CHECK(f.at() == "1:g2");
        REQUIRE(selection_select(&f.selected, f.views, 1, 6));
        CHECK(f.navigate(selection_move::right));
        CHECK(f.at() == "1:g6");
    }
}

TEST_CASE("selection: a grid section of one item leaves left and right to the text cursor", "[selection]") {
    fixture f{1};
    test_fill_section(&f.sections[0], "g", 1);
    f.sections[0].layout = section_layout::grid;
    f.update();

    CHECK_FALSE(f.navigate(selection_move::left));
    CHECK_FALSE(f.navigate(selection_move::right));
    CHECK(f.at() == "0:g0");
}

TEST_CASE("selection: page keys go to the first item of adjacent sections", "[selection]") {
    fixture f{4};
    test_fill_section(&f.sections[0], "a", 3);
    test_fill_section(&f.sections[1], "b", 0, 1);
    test_fill_section(&f.sections[2], "c", 3);
    f.update();
    REQUIRE(selection_select(&f.selected, f.views, 0, 2));

    CHECK(f.navigate(selection_move::page_down));
    CHECK(f.at() == "2:c0");
    CHECK(f.navigate(selection_move::page_down));
    CHECK(f.at() == "2:c0");
    CHECK(f.navigate(selection_move::down));
    CHECK(f.navigate(selection_move::page_up));
    CHECK(f.at() == "0:a0");
    CHECK(f.navigate(selection_move::page_up));
    CHECK(f.at() == "0:a0");
}

TEST_CASE("selection: nothing to navigate or select", "[selection]") {
    fixture f{2};
    test_fill_section(&f.sections[0], "a", 0, 1);
    f.update();
    CHECK_FALSE(f.navigate(selection_move::down));
    CHECK_FALSE(f.navigate(selection_move::page_down));
    CHECK_FALSE(selection_select(&f.selected, f.views, 0, 0));
    CHECK(f.at() == "none");
}
