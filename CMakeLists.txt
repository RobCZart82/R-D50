cmake_minimum_required(VERSION 3.16)
project(RD50 VERSION 0.5.0 LANGUAGES CXX)

add_library(rd50_core INTERFACE)
target_compile_features(rd50_core INTERFACE cxx_std_17)
target_include_directories(rd50_core INTERFACE source/core)

add_executable(probe source/cli/probe.cpp)
target_link_libraries(probe PRIVATE rd50_core)

include(CTest)
if(BUILD_TESTING)
    foreach(suite IN ITEMS core alu product memory addressing calls bit bank pcm voice event mixer clock bridge diagnostic)
        add_executable(${suite}_tests tests/${suite}_tests.cpp)
        target_link_libraries(${suite}_tests PRIVATE rd50_core)
        add_test(NAME ${suite} COMMAND ${suite}_tests)
    endforeach()
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME probe_sequence COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/probe_sequence.py $<TARGET_FILE:probe>)
    endif()
endif()
