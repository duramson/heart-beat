# Heart.beat(); -- Zephyr-Schale (XIAO nRF52840 Sense) um den portablen heart_core.
# heart_core.c wird WORTGLEICH aus firmware-c6/main wiederverwendet (single source).
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(heartbeat_nrf)

set(CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../firmware-c6/main)

target_sources(app PRIVATE
    src/main.c
    src/shared_state.c
    src/ble_hrs.c
    src/imu_tap.c
    ${CORE_DIR}/heart_core.c
)
target_include_directories(app PRIVATE ${CORE_DIR})
