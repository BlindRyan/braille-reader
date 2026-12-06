cmake_minimum_required(VERSION 3.18)
project(brailleread C CXX)

# liblouis (LGPL-2.1) is built as its own shared library.
file(GLOB LOUIS_SRC ${CMAKE_CURRENT_SOURCE_DIR}/liblouis/*.c)
add_library(louis SHARED ${LOUIS_SRC})
target_include_directories(louis PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/liblouis)
target_compile_options(louis PRIVATE -w -O2)

add_library(brailleread SHARED braille_engine.cpp reader.cpp jni_bridge.cpp)
target_compile_options(brailleread PRIVATE -O3 -fno-finite-math-only)
target_link_libraries(brailleread louis android log)
