cmake_minimum_required(VERSION 3.16)

# Wi-Fi 密码等写在 sdkconfig.local.defaults（不进 git，模板见 sdkconfig.local.defaults.example）
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.local.defaults")
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.local.defaults")
else()
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32s3-ns2pad)
