# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.5)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)

include_directories(
    ${CMAKE_SOURCE_DIR}/managed_components/espressif__esp-zboss-lib/include
    ${CMAKE_SOURCE_DIR}/managed_components/espressif__esp-zigbee-lib/include
)

project(ZigbeeStudy)