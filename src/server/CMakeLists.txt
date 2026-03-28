cmake_minimum_required(VERSION 3.22)
project(myvh_server C)

add_executable(MyVH-Server
    server_main.c
    server_config.c
    device_enum.c
    winusb_ops.c
    tcp_listener.c
    usbip_session.c
)

target_include_directories(MyVH-Server
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/third_party/inih
)

target_link_libraries(MyVH-Server
    PRIVATE
        myvh_common
        inih
        setupapi
        winusb
        cfgmgr32
        ws2_32
        mswsock
)

# Copy default config to build dir
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/server.ini.example
               ${CMAKE_CURRENT_BINARY_DIR}/server.ini.example COPYONLY)
