# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# 额外的组件目录（ESP-IDF 默认只扫描工程根目录下的 components/）：
#   BSP        -> 组件名 BSP（自己写的驱动）
#   lvgl8.3    -> 该目录下含 lvgl/ 与 porting/ 两个组件
set(EXTRA_COMPONENT_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP
    ${CMAKE_CURRENT_SOURCE_DIR}/lvgl8.3)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ESP_Freertos)

# ESP-IDF 5.4.0 compatibility shim for esp-dl 3.3.x (MALLOC_CAP_SIMD added in 5.4.1)
idf_build_set_property(COMPILE_OPTIONS "-DMALLOC_CAP_SIMD=0" APPEND)
