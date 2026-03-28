cmake_minimum_required(VERSION 3.22)
project(myvh_nat C)

if(NOT MYVH_ENABLE_NAT)
    # Provide an empty interface target so other CMakeLists can always link
    add_library(myvh_nat INTERFACE)
    return()
endif()

add_library(myvh_nat STATIC
    p2p_traversal.c
)

target_include_directories(myvh_nat
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE ${CMAKE_SOURCE_DIR}/third_party/libjuice/include
)

target_compile_definitions(myvh_nat PUBLIC MYVH_ENABLE_NAT)

target_link_libraries(myvh_nat
    PUBLIC  myvh_common
    PRIVATE juice-static
            $<$<PLATFORM_ID:Windows>:ws2_32>
            $<$<PLATFORM_ID:Windows>:iphlpapi>
)
