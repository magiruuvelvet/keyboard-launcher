# directory scope of every third-party target, which gives dependencies their own build type
# (cmake/dep_build_type.cmake). target definitions stay in cmake/dependencies.cmake
include("${PROJECT_SOURCE_DIR}/cmake/dep_build_type.cmake")
include("${PROJECT_SOURCE_DIR}/cmake/dependencies.cmake")
