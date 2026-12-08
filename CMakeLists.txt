cmake_minimum_required(VERSION 3.20)
project(neutral_atom_viz C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(raylib REQUIRED)

add_executable(neutral_atom_viz
    src/main.c
    src/sim.c
    src/render.c
)

target_include_directories(neutral_atom_viz PRIVATE src)
target_link_libraries(neutral_atom_viz PRIVATE raylib)

if(APPLE)
    target_link_libraries(neutral_atom_viz PRIVATE
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
endif()

target_compile_options(neutral_atom_viz PRIVATE -Wall -Wextra -Wpedantic)
