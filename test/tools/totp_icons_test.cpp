#include "core/paths.h"
#include "test_scratch.h"
#include "tools/totp/totp_icons.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <vector>

#include <sys/stat.h>

namespace {

// a database path in a scratch directory and the icons directory beside it
struct fixture final {
    test_scratch_dir dir;
    std::string database;
    std::string icons;

    explicit fixture() : database(paths_join(dir.path, "totp.kltotp")), icons(paths_join(dir.path, "icons")) {}
};

} // namespace

TEST_CASE("totp tool: an image inside the icons directory stays with its normalized path", "[tools][totp]") {
    fixture f;
    REQUIRE(::mkdir(f.icons.c_str(), 0700) == 0);
    REQUIRE(::mkdir(paths_join(f.icons, "brands").c_str(), 0700) == 0);
    test_write_file(paths_join(f.icons, "brands/generic.svg"), "<svg/>");

    std::string stored;
    std::string error;
    REQUIRE(totp_icons_place(f.database, f.dir.path + "/./icons/other/../brands//generic.svg", &stored, &error));
    CHECK(stored == "icons/brands/generic.svg");

    std::vector<std::string> names;
    REQUIRE(test_list_dir(f.icons, &names));
    CHECK(names == std::vector<std::string>{"brands"});
}

TEST_CASE("totp tool: an image outside the icons directory is copied there", "[tools][totp]") {
    fixture f;
    test_write_file(paths_join(f.dir.path, "generic.svg"), "<svg/>");

    std::string stored;
    std::string error;
    REQUIRE(totp_icons_place(f.database, paths_join(f.dir.path, "generic.svg"), &stored, &error));
    CHECK(stored == "icons/generic.svg");
    CHECK(test_read_file(paths_join(f.icons, "generic.svg")) == std::optional<std::string>{"<svg/>"});

    struct stat st{};
    REQUIRE(::stat(f.icons.c_str(), &st) == 0);
    CHECK((st.st_mode & 0777) == 0700);
    REQUIRE(::stat(paths_join(f.icons, "generic.svg").c_str(), &st) == 0);
    CHECK((st.st_mode & 0777) == 0600);
}

TEST_CASE("totp tool: an icons file of the same name and content is reused", "[tools][totp]") {
    fixture f;
    REQUIRE(::mkdir(f.icons.c_str(), 0700) == 0);
    test_write_file(paths_join(f.icons, "generic.svg"), "<svg/>");
    test_write_file(paths_join(f.dir.path, "generic.svg"), "<svg/>");

    std::string stored;
    std::string error;
    REQUIRE(totp_icons_place(f.database, paths_join(f.dir.path, "generic.svg"), &stored, &error));
    CHECK(stored == "icons/generic.svg");
}

TEST_CASE("totp tool: an icons file of the same name and other content refuses the image", "[tools][totp]") {
    fixture f;
    REQUIRE(::mkdir(f.icons.c_str(), 0700) == 0);
    test_write_file(paths_join(f.icons, "generic.svg"), "<svg/>");
    test_write_file(paths_join(f.dir.path, "generic.svg"), "<svg></svg>");

    std::string stored;
    std::string error;
    CHECK_FALSE(totp_icons_place(f.database, paths_join(f.dir.path, "generic.svg"), &stored, &error));
    CHECK(test_read_file(paths_join(f.icons, "generic.svg")) == std::optional<std::string>{"<svg/>"});
}
