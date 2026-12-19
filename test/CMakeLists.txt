# loader test libraries
set(test_plugin_dir "${CMAKE_CURRENT_BINARY_DIR}/plugins")

function(kbd_launcher_test_plugin variant)
    set(target kbd_launcher_test_plugin_${variant})
    add_library(${target} MODULE core/plugin_loader_fixture.c)
    set_target_properties(${target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME fixture-${variant}
        LIBRARY_OUTPUT_DIRECTORY "${test_plugin_dir}"
        C_STANDARD 99
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_compile_definitions(${target} PRIVATE ${ARGN})
    target_link_libraries(${target} PRIVATE kbd_launcher_first_party)
endfunction()

kbd_launcher_test_plugin(valid)
kbd_launcher_test_plugin(no_entry KBL_TEST_NO_ENTRY)

add_executable(kbd_launcher_tests
    sanitizer_options.cpp

    core/config_test.cpp
    core/env_test.cpp
    core/example_config_test.cpp
    core/filter_test.cpp
    core/host_test.cpp
    core/i18n_test.cpp
    core/instance_test.cpp
    core/ipc_test.cpp
    core/lock_test.cpp
    core/log_test.cpp
    core/paths_test.cpp
    core/plugin_abi_c.c
    core/plugin_abi_test.cpp
    core/plugin_loader_test.cpp
    core/results_test.cpp
    core/selection_test.cpp
    core/spawn_test.cpp
    core/trigger_test.cpp
    core/utf8_test.cpp
    core/yaml_doc_test.cpp

    ui/keys_test.cpp
    ui/menu_place_test.cpp
    ui/qml_rules_test.cpp
    ui/result_rows_test.cpp
    "${PROJECT_SOURCE_DIR}/src/ui/keys.cpp"
    "${PROJECT_SOURCE_DIR}/src/ui/menu_place.cpp"
    "${PROJECT_SOURCE_DIR}/src/ui/result_rows.cpp"
)

# test/ holds the shared test_ helpers
target_include_directories(kbd_launcher_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

# the directory of one variant is the directory of all. multi-config generators add a subdirectory
target_compile_definitions(kbd_launcher_tests PRIVATE
    KBD_LAUNCHER_TEST_PLUGIN_DIR="$<TARGET_FILE_DIR:kbd_launcher_test_plugin_valid>"
    KBD_LAUNCHER_TEST_QML_DIR="${PROJECT_SOURCE_DIR}/src/ui/qml"
)

add_dependencies(kbd_launcher_tests
    kbd_launcher_test_plugin_valid
    kbd_launcher_test_plugin_no_entry
)

# bundled plugins share one output directory, the first built one gives it
set(bundled_plugin_dir "")
foreach(plugin IN ITEMS mpv unicode calc status_codes freerdp uuid desktop_entries pass virsh dns totp kiten)
    if(TARGET kbd_launcher_plugin_${plugin})
        target_sources(kbd_launcher_tests PRIVATE plugins/${plugin}_test.cpp)
        add_dependencies(kbd_launcher_tests kbd_launcher_plugin_${plugin})
        if(bundled_plugin_dir STREQUAL "")
            set(bundled_plugin_dir "$<TARGET_FILE_DIR:kbd_launcher_plugin_${plugin}>")
        endif()
    endif()
endforeach()

# the command line rules are tested without entry files
target_sources(kbd_launcher_tests PRIVATE
    plugins/desktop_exec_test.cpp
    "${PROJECT_SOURCE_DIR}/src/plugins/desktop-entries/desktop_exec.cpp"
)

# item titles, usernames and order are tested without a Secret Service
if(TARGET kbd_launcher_plugin_pass)
    target_sources(kbd_launcher_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/plugins/pass/pass_entry.cpp")
endif()

# titles are tested without libkiten, which only the plugin itself links
if(TARGET kbd_launcher_plugin_kiten)
    target_sources(kbd_launcher_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/plugins/kiten/kiten_format.cpp")
endif()

# the test driver keeps test:///default's state only while a connection is open, which the tests
# hold themselves to see what invoke changed
if(TARGET kbd_launcher_plugin_virsh)
    target_link_libraries(kbd_launcher_tests PRIVATE PkgConfig::VIRT)
endif()

# record texts are tested on built responses, without a resolver
if(TARGET kbd_launcher_plugin_dns)
    target_sources(kbd_launcher_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/plugins/dns/dns_text.cpp")
    target_link_libraries(kbd_launcher_tests PRIVATE PkgConfig::CARES)
    if(KBD_LAUNCHER_BUILD_DNS_ICU)
        target_compile_definitions(kbd_launcher_tests PRIVATE KBD_LAUNCHER_DNS_ICU U_SHOW_CPLUSPLUS_API=0)
        target_link_libraries(kbd_launcher_tests PRIVATE PkgConfig::DNS_ICU)
    endif()
endif()

# codes, codecs, URIs and the file format are tested on the shared library, databases are written through it
if(TARGET kbd_launcher_totp_core)
    target_sources(kbd_launcher_tests PRIVATE plugins/totp_core_test.cpp)
    target_link_libraries(kbd_launcher_tests PRIVATE kbd_launcher_totp_core)
endif()

# image placement is tested without running the tool
if(TARGET kbd_launcher_totp_tool)
    target_sources(kbd_launcher_tests PRIVATE
        tools/totp_icons_test.cpp
        "${PROJECT_SOURCE_DIR}/src/tools/totp/totp_icons.cpp"
    )
endif()

if(KBD_LAUNCHER_BUILD_MPV_THUMBNAILS)
    target_compile_definitions(kbd_launcher_tests PRIVATE KBD_LAUNCHER_MPV_THUMBNAILS)
endif()
if(KBD_LAUNCHER_BUILD_MPV_ICU)
    target_compile_definitions(kbd_launcher_tests PRIVATE KBD_LAUNCHER_MPV_ICU)
endif()

if(NOT bundled_plugin_dir STREQUAL "")
    target_compile_definitions(kbd_launcher_tests PRIVATE
        KBD_LAUNCHER_TEST_BUNDLED_PLUGIN_DIR="${bundled_plugin_dir}"
    )
endif()

set_target_properties(kbd_launcher_tests PROPERTIES
    OUTPUT_NAME kbd-launcher-tests
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

target_link_libraries(kbd_launcher_tests PRIVATE
    kbd_launcher_first_party
    kbd_launcher_core
    kbd_launcher_builtins
    Catch2::Catch2WithMain
)
