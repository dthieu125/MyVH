cmake_minimum_required(VERSION 3.22)
project(MyVH-GUI C)

# GUI target: WIN32 = WinMain entry, no console window
add_executable(MyVH-GUI WIN32
    tray.c
    myvh.rc

    # Server-side library sources (without server_main.c entry point)
    ../server/server_config.c
    ../server/device_enum.c
    ../server/tcp_listener.c
    ../server/winusb_ops.c
    ../server/usbip_session.c

    # Client-side library sources (without client_main.c entry point)
    ../client/usbip_client.c
    ../client/vhci_interface.c
)

target_include_directories(MyVH-GUI PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}          # resource.h
    ${CMAKE_SOURCE_DIR}/src/common
    ${CMAKE_SOURCE_DIR}/src/server
    ${CMAKE_SOURCE_DIR}/src/client
    ${CMAKE_SOURCE_DIR}/third_party/inih
)

target_compile_definitions(MyVH-GUI PRIVATE
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    # Suppress SDK compat warnings already handled globally
)

target_link_libraries(MyVH-GUI PRIVATE
    myvh_common
    inih
    ws2_32
    mswsock
    setupapi
    winusb
    cfgmgr32
    shell32
    comctl32
    $<$<BOOL:${MYVH_ENABLE_TLS}>:mbedtls>
)

if(MSVC)
    target_compile_options(MyVH-GUI PRIVATE
        /W4 /WX /utf-8
        /wd4005   # macro redefinition
        /wd5105   # winbase.h 'defined' expansion (SDK 10.0.19041)
        /wd4100   # unreferenced formal parameter (dialogs use (void))
    )
endif()
