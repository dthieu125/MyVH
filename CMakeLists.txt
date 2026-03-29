cmake_minimum_required(VERSION 3.22)
project(MyVH VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── Build options ──────────────────────────────────────────────────────────────
option(MYVH_ENABLE_TLS   "Enable mbedTLS encryption"         ON)
option(MYVH_ENABLE_NAT   "Enable libjuice NAT traversal"     ON)
option(MYVH_BUILD_TESTS  "Build unit tests"                  ON)
option(MYVH_BUILD_RELAY  "Build standalone relay server"     ON)

# ── Compiler / linker settings (MSVC) ─────────────────────────────────────────
if(MSVC)
    add_compile_options(
        /W4 /WX /utf-8
        /wd4200   # zero-length array in struct
        /wd4005   # macro redefinition (WIN32_LEAN_AND_MEAN from SDK vs our def)
        /wd5105   # winbase.h 'defined' in macro expansion (SDK 10.0.19041 bug)
    )
    add_compile_definitions(
        _WIN32_WINNT=0x0A00   # Windows 10+
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
    )
endif()

# ── Third-party libraries ──────────────────────────────────────────────────────
add_subdirectory(third_party/inih)

if(MYVH_ENABLE_TLS)
    set(ENABLE_TESTING  OFF CACHE BOOL "" FORCE)
    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/mbedtls)
endif()

if(MYVH_ENABLE_NAT)
    set(NO_TESTS ON CACHE BOOL "" FORCE)
    add_subdirectory(third_party/libjuice)
endif()

# ── Common library (shared between server + client) ───────────────────────────
add_subdirectory(src/common)

# ── Server executable ──────────────────────────────────────────────────────────
add_subdirectory(src/server)

# ── Client executable ─────────────────────────────────────────────────────────
add_subdirectory(src/client)

# ── Relay server ──────────────────────────────────────────────────────────────
if(MYVH_BUILD_RELAY)
    add_subdirectory(src/nat)
endif()

# ── Win32 System Tray GUI ──────────────────────────────────────────────────────
option(MYVH_BUILD_GUI "Build Win32 system tray GUI" ON)
if(MYVH_BUILD_GUI AND WIN32)
    add_subdirectory(src/gui)
endif()

# ── Unit tests ─────────────────────────────────────────────────────────────────
if(MYVH_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
