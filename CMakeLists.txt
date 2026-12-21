cmake_minimum_required(VERSION 3.16)
project(systemc_ffn_accelerator LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SystemC REQUIRED IMPORTED_TARGET systemc)

add_library(ffn_math reference.cpp tiles.cpp)
target_include_directories(ffn_math PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_library(ffn_model
    sim/compute.cpp sim/compute_die.cpp sim/dma_router.cpp sim/link.cpp
    sim/schedules.cpp sim/sequencer.cpp sim/soc.cpp sim/sram.cpp sim/trace.cpp sim/vector_unit.cpp)
target_include_directories(ffn_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/sim)
target_link_libraries(ffn_model PUBLIC ffn_math PkgConfig::SystemC)

add_executable(ffn_compare sim/main.cpp sim/report.cpp)
target_link_libraries(ffn_compare PRIVATE ffn_model)

include(CTest)
if(BUILD_TESTING)
    add_executable(reference_check main.cpp)
    target_link_libraries(reference_check PRIVATE ffn_math)
    add_test(NAME reference_check COMMAND reference_check)

    foreach(check IN ITEMS backpressure_check compute_check die_projection_check dma_tx_check down_tile_check
                           projection_store_check schedule_a_gating_check schedule_c_overlap_check sram_check
                           vector_add_check vector_gate_check)
        add_executable(${check} tests/${check}.cpp)
        target_link_libraries(${check} PRIVATE ffn_model)
        add_test(NAME ${check} COMMAND ${check})
    endforeach()
    add_test(NAME ffn_toy COMMAND ffn_compare --case toy)
    add_test(NAME ffn_ragged COMMAND ffn_compare --case ragged --engines 3)
    add_test(NAME ffn_backpressure COMMAND ffn_compare --case ragged --engines 4 --rx 1 --depth 1 --z-slots 1)
    add_test(NAME ffn_full COMMAND ffn_compare)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME cycle_trace_check
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cycle_trace_check.py
                         $<TARGET_FILE:ffn_compare>)
    endif()
endif()
