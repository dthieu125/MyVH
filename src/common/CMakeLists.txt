cmake_minimum_required(VERSION 3.22)
project(myvh_common C)

add_library(myvh_common STATIC
    myvh_log.c
    myvh_socket.c
    $<$<BOOL:${MYVH_ENABLE_TLS}>:tls_wrapper.c>
)

target_include_directories(myvh_common
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(myvh_common
    PUBLIC
        $<$<PLATFORM_ID:Windows>:ws2_32>
        $<$<BOOL:${MYVH_ENABLE_TLS}>:mbedtls>
)

if(MYVH_ENABLE_TLS)
    target_compile_definitions(myvh_common PUBLIC MYVH_ENABLE_TLS)
    target_include_directories(myvh_common
        PUBLIC ${CMAKE_SOURCE_DIR}/third_party/mbedtls/include)
endif()
