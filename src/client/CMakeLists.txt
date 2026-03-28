cmake_minimum_required(VERSION 3.22)
project(myvh_client C)

add_executable(MyVH-Client
    client_main.c
    usbip_client.c
    vhci_interface.c
)

target_include_directories(MyVH-Client
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(MyVH-Client
    PRIVATE
        myvh_common
        ws2_32
)
