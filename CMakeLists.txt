cmake_minimum_required(VERSION 3.16.0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Skip the components that src/CMakeLists.txt doesn't need
idf_build_set_property(MINIMAL_BUILD ON)
project(ha_eink)
