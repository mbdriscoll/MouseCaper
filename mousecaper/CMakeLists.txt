cmake_minimum_required(VERSION 3.10)
project(MouseCaper C)

add_application(MouseCaper main.c)
target_link_libraries(MouseCaper m)

set_target_properties(MouseCaper PROPERTIES COMPILE_OPTIONS "-ffunction-sections;-Wall")
if(CMAKE_SYSTEM_NAME MATCHES Retro68)
    set_target_properties(MouseCaper PROPERTIES
        LINK_FLAGS "-Wl,-gc-sections -Wl,--mac-strip-macsbug")
else()
    set_target_properties(MouseCaper PROPERTIES
        LINK_FLAGS "-Wl,-gc-sections")
endif()
