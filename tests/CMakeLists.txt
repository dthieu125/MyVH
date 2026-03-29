cmake_minimum_required(VERSION 3.22)
project(MyVHTests C)

# ── test_usbip_protocol ──────────────────────────────────────────────────────
add_executable(test_usbip_protocol test_usbip_protocol.c)
target_include_directories(test_usbip_protocol PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_usbip_protocol PRIVATE ws2_32)
add_test(NAME usbip_protocol COMMAND test_usbip_protocol)

# ── test_server_config ───────────────────────────────────────────────────────
# server_config.c is not part of myvh_common, so include it directly
add_executable(test_server_config
    test_server_config.c
    ${CMAKE_SOURCE_DIR}/src/server/server_config.c
)
target_include_directories(test_server_config PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/third_party/inih
)
target_link_libraries(test_server_config PRIVATE myvh_common inih ws2_32)
add_test(NAME server_config COMMAND test_server_config)

# ── test_myvh_log ────────────────────────────────────────────────────────────
add_executable(test_myvh_log test_myvh_log.c)
target_include_directories(test_myvh_log PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_myvh_log PRIVATE myvh_common ws2_32)
add_test(NAME myvh_log COMMAND test_myvh_log)

