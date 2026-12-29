cmake_minimum_required(VERSION 3.20)
project(shooting_pc_sim LANGUAGES NONE)

# TinyCC is the isolated C-only Windows fallback; LVGL 9.5.0's desktop
# CMake entry also enables C++, which is unnecessary for this application.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_target(pc_sim ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/build_pc.py"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    VERBATIM
)
