cmake_minimum_required(VERSION 3.22)
project(inih C)

add_library(inih STATIC ini.c)

target_include_directories(inih
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}
)

# Suppress warnings from third-party code
if(MSVC)
    target_compile_options(inih PRIVATE /W0)
endif()
