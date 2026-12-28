cmake_minimum_required(VERSION 3.25)
project(station LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_library(readings src/reading.cpp src/summary.cpp)
target_include_directories(readings PUBLIC src)
target_compile_options(readings PRIVATE -Wall -Wextra)

add_executable(station src/main.cpp)
target_link_libraries(station PRIVATE readings)
