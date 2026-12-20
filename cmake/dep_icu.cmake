find_package(PkgConfig REQUIRED)
pkg_check_modules(ICU REQUIRED IMPORTED_TARGET icu-uc)

message(STATUS "kbd-launcher: ICU ${ICU_VERSION}")
