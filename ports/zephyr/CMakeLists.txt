cmake_minimum_required(VERSION 3.20.0)

# Sysbuild (the default in nRF Connect SDK) hands its cache over only inside
# find_package(Zephyr), which is too late for choosing the variant overlay.
if(SYSBUILD_CACHE AND EXISTS "${SYSBUILD_CACHE}")
    file(STRINGS "${SYSBUILD_CACHE}" sysbuild_hw_variant REGEX "^HW_VARIANT:[A-Z]+=")
    if(sysbuild_hw_variant)
        string(REGEX REPLACE "^HW_VARIANT:[A-Z]+=" "" sysbuild_hw_variant "${sysbuild_hw_variant}")
        set(HW_VARIANT "${sysbuild_hw_variant}" CACHE STRING "Hardware variant" FORCE)
    endif()
endif()

# Keep the STM32 build's variant names; hardware values live in board overlays.
set(HW_VARIANT "915_TCXO" CACHE STRING "Hardware variant: 868_XTAL, 868_TCXO, 915_XTAL, or 915_TCXO")
set(hw_variants "868_XTAL" "868_TCXO" "915_XTAL" "915_TCXO")
set_property(CACHE HW_VARIANT PROPERTY STRINGS ${hw_variants})
if(NOT HW_VARIANT IN_LIST hw_variants)
    message(FATAL_ERROR "Invalid HW_VARIANT: ${HW_VARIANT}. Must be one of: 868_XTAL, 868_TCXO, 915_XTAL, 915_TCXO")
endif()

string(TOLOWER "${HW_VARIANT}" hw_variant_file)
set(hw_variant_overlay "${CMAKE_CURRENT_SOURCE_DIR}/boards/ropixon/at_lora_dongle/variants/${hw_variant_file}.overlay")
# User EXTRA_DTC_OVERLAY_FILE entries follow the selected variant, so a specific
# module revision can override TCXO voltage without changing shared application code.
list(PREPEND EXTRA_DTC_OVERLAY_FILE "${hw_variant_overlay}")
message(STATUS "Hardware variant: ${HW_VARIANT}")

list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
list(APPEND DTS_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(at_lora_dongle_nrf54l05 LANGUAGES C)

set(FW_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_include_directories(app BEFORE PRIVATE
    include
    ${FW_ROOT}/Core/Inc
    ${FW_ROOT}/Modules/ATInterface
    ${FW_ROOT}/Modules/Tasks/MainTask
    ${FW_ROOT}/Modules/Tasks/RFTask
    ${FW_ROOT}/Modules/NVMA
    ${FW_ROOT}/Modules/RF/Inc
    ${FW_ROOT}/Modules/RF/SX1262/Inc
)
target_sources(app PRIVATE
    src/main.c
    src/rtos.c
    src/Log.c
    src/portZephyr.c
    src/NVMA.c
    src/platform_gpio.c
    src/sx126x_hal.c
    ${FW_ROOT}/Core/Src/Constrain.c
    ${FW_ROOT}/Modules/ATInterface/AT_cmd.c
    ${FW_ROOT}/Modules/Tasks/MainTask/Main_task.c
    ${FW_ROOT}/Modules/Tasks/MainTask/general_sys_cmd.c
    ${FW_ROOT}/Modules/Tasks/MainTask/auxPin_logic.c
    ${FW_ROOT}/Modules/Tasks/RFTask/RF_Task.c
    ${FW_ROOT}/Modules/RF/Src/radio_user.c
    ${FW_ROOT}/Modules/RF/SX1262/Src/lr_fhss_mac.c
    ${FW_ROOT}/Modules/RF/SX1262/Src/ral_sx126x_bsp.c
    ${FW_ROOT}/Modules/RF/SX1262/Src/ral_sx126x.c
    ${FW_ROOT}/Modules/RF/SX1262/Src/ralf_sx126x.c
    ${FW_ROOT}/Modules/RF/SX1262/Src/sx126x_lr_fhss.c
    ${FW_ROOT}/Modules/RF/SX1262/Src/sx126x.c
)
