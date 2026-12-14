#include "core/plugin_abi.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "test_plugin.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <libvirt/libvirt.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using settings_list = std::vector<std::pair<std::string, std::string>>;

bool refused(settings_list settings, std::vector<std::string> empty_lists = {}) {
    test_recorder rec;
    rec.plugin = "virsh";
    rec.settings = std::move(settings);
    rec.empty_lists = std::move(empty_lists);
    return test_plugin_create_fails(&rec);
}

std::string domain_xml(std::string_view name, std::string_view extra, std::string_view runstate) {
    return "<domain type='test' xmlns:test='http://libvirt.org/schemas/domain/test/1.0'>"
           "<name>" +
           std::string{name} +
           "</name>" +
           std::string{extra} +
           "<memory>1048576</memory><os><type>hvm</type></os>"
           "<test:runstate>" +
           std::string{runstate} +
           "</test:runstate></domain>";
}

constexpr std::string_view V4_NIC = "<interface type='network'><source network='v4'/></interface>";
constexpr std::string_view V6_NIC = "<interface type='network'><source network='v6'/></interface>";

// active domains get IDs from 1 in file order. the test driver hands an interface on a network the
// range start plus 20 * (id - 1) + interface index + 1
std::string node_xml() {
    std::string xml = "<node>";
    xml += domain_xml("web", "<title>Web server</title><devices>" + std::string{V4_NIC} + "</devices>", "1");
    xml += domain_xml("db", "<devices>" + std::string{V6_NIC} + "</devices>", "3");
    xml += domain_xml("dual", "<devices>" + std::string{V6_NIC} + std::string{V4_NIC} + "</devices>", "1");
    xml += domain_xml("zeta", "<title>Web server</title>", "1");
    xml += domain_xml("sleepy", "", "7");
    xml += domain_xml("broken", "", "6");
    xml += domain_xml("off", "<uuid>6695EB01-F6A4-8304-79AA-97F2502E193F</uuid><title>Archive</title>", "5");
    xml += domain_xml("alpha", "", "5");
    xml += "<network><name>v4</name><bridge name='br4'/>"
           "<ip address='10.0.0.1' netmask='255.255.255.0'><dhcp><range start='10.0.0.10' end='10.0.0.99'/>"
           "</dhcp></ip></network>";
    xml += "<network><name>v6</name><bridge name='br6'/>"
           "<ip family='ipv6' address='fd00::1' prefix='64'><dhcp><range start='fd00::10' end='fd00::ff'/>"
           "</dhcp></ip></network>";
    xml += "</node>";
    return xml;
}

// a recorder whose uri is a test driver file holding node_xml
struct test_node final {
    test_scratch_dir dir;
    test_recorder rec;

    explicit test_node() {
        const std::string path = str_path_join(this->dir.path, "node.xml");
        test_write_file(path, node_xml());
        this->rec.plugin = "virsh";
        this->rec.settings.emplace_back("uri", "test://" + path);
    }
};

std::vector<std::string> labels_of(const result_item &item) {
    std::vector<std::string> labels;
    for (const result_action &action : item.actions) {
        labels.push_back(action.label);
    }
    return labels;
}

std::vector<std::string> keys_of(const std::vector<result_item> &items) {
    std::vector<std::string> keys;
    for (const result_item &item : items) {
        keys.push_back(item.key);
    }
    return keys;
}

const result_item &item_of(const std::vector<result_item> &items, std::string_view key) {
    for (const result_item &item : items) {
        if (item.key == key) {
            return item;
        }
    }
    FAIL("no item " << key);
    return items.front();
}

const result_action &action_of(const result_item &item, std::string_view label) {
    for (const result_action &action : item.actions) {
        if (action.label == label) {
            return action;
        }
    }
    FAIL("no action " << label << " on " << item.key);
    return item.actions.front();
}

// test:///default keeps its state only while a connection is open, which this one holds
struct default_driver final {
    virConnectPtr conn;

    explicit default_driver() : conn(virConnectOpen("test:///default")) {
        REQUIRE(this->conn != nullptr);
    }

    ~default_driver() {
        virConnectClose(this->conn);
    }

    default_driver(const default_driver &) = delete;
    default_driver &operator=(const default_driver &) = delete;
};

constexpr std::string_view DEFAULT_ADDRESS = "192.168.122.3";

} // namespace

// create never connects, which keeps these independent of any daemon
TEST_CASE("virsh: create refuses invalid settings", "[.][plugins][virsh]") {
    CHECK(refused({{"uri", ""}}));
    CHECK(refused({}, {"viewer"}));
    CHECK(refused({{"viewer", ""}, {"viewer", "--full-screen"}}));
    CHECK(refused({{"icon_paused", ""}}));

    CHECK_FALSE(refused({}));
    CHECK_FALSE(refused({{"uri", "qemu:///session"}, {"viewer", "remote-viewer"}, {"icon_running", "~/run.png"}}));
}

TEST_CASE("virsh: active domains come first, each group by title, then by name", "[.][plugins][virsh]") {
    test_node node;
    test_run_plugin_query(&node.rec, std::nullopt);
    CHECK(node.rec.layout == section_layout::list);
    CHECK(node.rec.diagnostics.empty());
    CHECK(
        keys_of(node.rec.items) ==
        std::vector<std::string>{"web", "zeta", "broken", "db", "dual", "sleepy", "off", "alpha"});

    const result_item &web = item_of(node.rec.items, "web");
    CHECK(web.title == "Web server");
    CHECK(web.completion.empty());
    CHECK(item_of(node.rec.items, "db").title == "db");
    CHECK(item_of(node.rec.items, "off").title == "Archive");
}

TEST_CASE("virsh: the state shows in the subtitle and picks the image", "[.][plugins][virsh]") {
    test_node node;
    node.rec.settings.emplace_back("icon_crashed", "~/crashed.png");
    test_run_plugin_query(&node.rec, std::nullopt);
    const std::vector<result_item> &items = node.rec.items;

    CHECK(item_of(items, "zeta").subtitle == "Running");
    CHECK(item_of(items, "zeta").image == item_image{image_kind::icon, "media-playback-playing"});
    CHECK(item_of(items, "db").subtitle == "Paused \xC2\xB7 fd00::25");
    CHECK(item_of(items, "db").image == item_image{image_kind::icon, "media-playback-paused"});
    CHECK(item_of(items, "sleepy").subtitle == "Suspended");
    CHECK(item_of(items, "sleepy").image == item_image{image_kind::icon, "system-suspend"});
    CHECK(item_of(items, "broken").subtitle == "Crashed");
    CHECK(item_of(items, "broken").image == item_image{image_kind::file, "/home/user/crashed.png"});
    CHECK(item_of(items, "alpha").subtitle == "Stopped");
    CHECK(item_of(items, "alpha").image == item_image{image_kind::icon, "media-playback-stopped"});
}

TEST_CASE("virsh: the address is the first IPv4 over the interfaces, otherwise the first IPv6", "[.][plugins][virsh]") {
    test_node node;
    test_run_plugin_query(&node.rec, std::nullopt);
    CHECK(item_of(node.rec.items, "web").subtitle == "Running \xC2\xB7 10.0.0.11");
    CHECK(item_of(node.rec.items, "dual").subtitle == "Running \xC2\xB7 10.0.0.52");
    CHECK(item_of(node.rec.items, "db").subtitle == "Paused \xC2\xB7 fd00::25");
}

TEST_CASE("virsh: the filter reads title and name", "[.][plugins][virsh]") {
    test_node node;
    test_plugin_session session{&node.rec};
    test_session_query(&session, "WEB zeta");
    CHECK(keys_of(node.rec.items) == std::vector<std::string>{"zeta"});

    node.rec.items.clear();
    test_session_query(&session, "arch");
    CHECK(keys_of(node.rec.items) == std::vector<std::string>{"off"});
}

TEST_CASE("virsh: the actions depend on the state", "[.][plugins][virsh]") {
    test_node node;
    node.rec.settings.emplace_back("viewer", "remote-viewer");
    node.rec.settings.emplace_back("viewer", "--full-screen");
    test_run_plugin_query(&node.rec, std::nullopt);
    const std::vector<result_item> &items = node.rec.items;

    CHECK(
        labels_of(item_of(items, "web")) == std::vector<std::string>{"Open in virt-viewer", "Send shutdown request",
                                                "Send reboot request", "Copy IP address", "Copy name", "Copy UUID",
                                                "Force off"});
    CHECK(
        labels_of(item_of(items, "zeta")) == std::vector<std::string>{"Open in virt-viewer", "Send shutdown request",
                                                 "Send reboot request", "Copy name", "Copy UUID", "Force off"});
    CHECK(
        labels_of(item_of(items, "db")) ==
        std::vector<std::string>{"Open in virt-viewer", "Copy IP address", "Copy name", "Copy UUID", "Force off"});
    for (const std::string_view key : {"sleepy", "broken"}) {
        CHECK(
            labels_of(item_of(items, key)) ==
            std::vector<std::string>{"Open in virt-viewer", "Copy name", "Copy UUID", "Force off"});
    }

    const result_item &off = item_of(items, "off");
    CHECK(labels_of(off) == std::vector<std::string>{"Open in virt-viewer", "Boot", "Copy name", "Copy UUID"});

    const result_action &open = action_of(off, "Open in virt-viewer");
    CHECK(open.kind == action_kind::spawn);
    CHECK(
        open.args == std::vector<std::string>{"remote-viewer", "--full-screen", "--connect",
                         node.rec.settings.front().second, "--attach", "off"});
    CHECK(action_of(off, "Copy name").args == std::vector<std::string>{"off"});
    CHECK(action_of(off, "Copy UUID").args == std::vector<std::string>{"6695eb01-f6a4-8304-79aa-97f2502e193f"});
    CHECK(action_of(item_of(items, "web"), "Copy IP address").args == std::vector<std::string>{"10.0.0.11"});
}

TEST_CASE("virsh: autostart shows in the subtitle", "[.][plugins][virsh]") {
    const default_driver driver;
    virDomainPtr dom = virDomainLookupByName(driver.conn, "test");
    REQUIRE(dom != nullptr);
    REQUIRE(virDomainSetAutostart(dom, 1) == 0);
    virDomainFree(dom);

    test_recorder rec;
    rec.plugin = "virsh";
    rec.settings.emplace_back("uri", "test:///default");
    test_run_plugin_query(&rec, std::nullopt);
    REQUIRE(rec.items.size() == 1);
    CHECK(rec.items[0].subtitle == "Running \xC2\xB7 autostart \xC2\xB7 " + std::string{DEFAULT_ADDRESS});
}

TEST_CASE("virsh: invoke changes the state and keeps the window shown", "[.][plugins][virsh]") {
    const default_driver driver;
    test_recorder rec;
    rec.plugin = "virsh";
    rec.settings.emplace_back("uri", "test:///default");
    test_plugin_session session{&rec};
    const auto invoke = [&session](std::string_view id, std::string_view key) {
        return session.plugin->invoke(session.state, str_from(id), str_from(key));
    };
    const auto subtitle = [&session, &rec] {
        rec.items.clear();
        test_session_query(&session, std::nullopt);
        REQUIRE(rec.items.size() == 1);
        return rec.items[0].subtitle;
    };

    CHECK(subtitle() == "Running \xC2\xB7 " + std::string{DEFAULT_ADDRESS});
    CHECK(invoke("shutdown", "test") == KBL_INVOKE_KEEP_SHOWN);
    CHECK(subtitle() == "Stopped");
    CHECK(invoke("boot", "test") == KBL_INVOKE_KEEP_SHOWN);
    CHECK(subtitle().starts_with("Running"));
    CHECK(invoke("force-off", "test") == KBL_INVOKE_KEEP_SHOWN);
    CHECK(subtitle() == "Stopped");
    CHECK(rec.diagnostics.empty());
}

TEST_CASE("virsh: a failed invoke reports a diagnostic and keeps the results", "[.][plugins][virsh]") {
    const default_driver driver;
    test_recorder rec;
    rec.plugin = "virsh";
    rec.settings.emplace_back("uri", "test:///default");
    test_plugin_session session{&rec};
    test_session_query(&session, std::nullopt);

    CHECK(session.plugin->invoke(session.state, str_from("boot"), str_from("test")) == KBL_INVOKE_KEEP_RESULTS);
    CHECK(session.plugin->invoke(session.state, str_from("reboot"), str_from("gone")) == KBL_INVOKE_KEEP_RESULTS);
    CHECK(rec.diagnostics == std::vector<std::string>{"Cannot boot test", "The domain gone no longer exists"});
}

TEST_CASE("virsh: an unreachable connection reports a diagnostic", "[.][plugins][virsh]") {
    test_scratch_dir dir;
    test_recorder rec;
    rec.plugin = "virsh";
    const std::string uri = "test://" + str_path_join(dir.path, "missing.xml");
    rec.settings.emplace_back("uri", uri);
    test_run_plugin_query(&rec, std::nullopt);
    CHECK(rec.items.empty());
    CHECK(rec.diagnostics == std::vector<std::string>{"Cannot connect to libvirt at " + uri});
}
