cmake_minimum_required(VERSION 3.16)
project(lan_share C)

set(CMAKE_C_STANDARD 11)

# Adjust this if your raylib is in a different location
set(RAYLIB_ROOT "D:/Applications/raylib-5.5_win64_msvc16/raylib-5.5_win64_msvc16" CACHE PATH "raylib root")

add_executable(lan_share main.c)
target_include_directories(lan_share PRIVATE "${RAYLIB_ROOT}/include")

if (WIN32)
    target_sources(lan_share PRIVATE app.rc)
    target_link_directories(lan_share PRIVATE "${RAYLIB_ROOT}/lib")
    target_link_libraries(lan_share raylib winmm gdi32 opengl32 user32 shell32 advapi32 ws2_32 iphlpapi)
    target_compile_definitions(lan_share PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(lan_share PRIVATE /MD /utf-8)
    target_link_options(lan_share PRIVATE /SUBSYSTEM:WINDOWS)
else()
    find_package(Threads REQUIRED)
    # Try to find raylib in common locations; fallback to the provided root
    find_library(RAYLIB_LIB raylib HINTS "${RAYLIB_ROOT}/lib" /usr/local/lib /usr/lib)
    if (RAYLIB_LIB)
        target_link_libraries(lan_share -Wl,-Bstatic ${RAYLIB_LIB} -Wl,-Bdynamic m pthread dl rt GL X11)
    else()
        # Common Linux system install
        target_link_libraries(lan_share -Wl,-Bstatic raylib -Wl,-Bdynamic m pthread dl rt GL X11)
    endif()
endif()



