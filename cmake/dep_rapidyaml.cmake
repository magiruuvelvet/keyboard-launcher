kbd_launcher_require_submodule(rapidyaml)

# c4core ships vendored under ext/, standalone mode compiles it into the ryml target
set(RYML_STANDALONE ON)
set(RYML_SYSTEM_C4CORE OFF)

# DEV gates tests, benchmarks, docs, lint, valgrind and the -Werror/pedantic flag options
set(RYML_DEV OFF)
set(RYML_INSTALL OFF)
set(RYML_BUILD_TOOLS OFF)
set(RYML_BUILD_API OFF)
set(RYML_DBG OFF)
set(RYML_USE_LIBCXX OFF)
set(RYML_EXTRA_ALL OFF)
set(RYML_EXTRA_INTS OFF)
set(RYML_EXTRA_INTS_UTILS OFF)
set(RYML_EXTRA_INTS_TESTSUITE OFF)

# the default error handler aborts, config parsing installs its own callbacks per parse
set(RYML_DEFAULT_CALLBACKS ON)
set(RYML_DEFAULT_CALLBACK_USES_EXCEPTIONS OFF)

# c4Project.cmake calls cmake_minimum_required(VERSION 3.12), which leaves CMP0077 unset.
# option() would then drop the normal variables above and fall back to its own defaults
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
add_subdirectory("${KBD_LAUNCHER_LIBS_DIR}/rapidyaml" "${CMAKE_BINARY_DIR}/libs/rapidyaml" EXCLUDE_FROM_ALL SYSTEM)
unset(CMAKE_POLICY_DEFAULT_CMP0077)

target_link_libraries(ryml PRIVATE kbd_launcher_no_exceptions)
