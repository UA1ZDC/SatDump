cmake_minimum_required(VERSION 3.12)

file(GLOB_RECURSE SatDump_testing_CPPS main.cpp supernovas/*.c calceph/*.c)

add_executable(satdump-testing ${SatDump_testing_CPPS})
target_include_directories(satdump-testing PUBLIC src-testing src-core)

target_include_directories(satdump-testing PUBLIC ../plugins/firstparty_support)
#target_link_directories(satdump-testing PUBLIC /home/alan/Downloads/calceph/build/src)

# Link against the core
target_link_libraries(satdump-testing PUBLIC satdump_core sqlite3 firstparty_support) # mfhdf)

file(GLOB SatDump_predict_CPPS ${PROJECT_SOURCE_DIR}/src-core/libs/predict/*.c)

add_executable(satdump-coord-system-rotator-test
    coord_system_rotator_test.cpp
    ${PROJECT_SOURCE_DIR}/src-core/common/tracking/obj_tracker/coord_system_rotator.cpp
    ${SatDump_predict_CPPS}
)
target_include_directories(satdump-coord-system-rotator-test PRIVATE ${PROJECT_SOURCE_DIR}/src-core)

if(UNIX AND NOT APPLE)
    target_link_libraries(satdump-coord-system-rotator-test PRIVATE m)
endif()

add_test(NAME coord-system-rotator COMMAND satdump-coord-system-rotator-test)

add_executable(satdump-anglespeed-protocol-test
    anglespeed_protocol_test.cpp
    ${PROJECT_SOURCE_DIR}/src-core/common/tracking/rotator/anglespeed_protocol.cpp
)
target_include_directories(satdump-anglespeed-protocol-test PRIVATE ${PROJECT_SOURCE_DIR}/src-core)

add_test(NAME anglespeed-protocol COMMAND satdump-anglespeed-protocol-test)

if(UNIX AND NOT APPLE)
    add_executable(satdump-anglespeed-handler-test
        anglespeed_handler_test.cpp
    )
    target_include_directories(satdump-anglespeed-handler-test PRIVATE ${PROJECT_SOURCE_DIR}/src-core)
    target_link_libraries(satdump-anglespeed-handler-test PRIVATE satdump_core util)
    add_test(NAME anglespeed-handler COMMAND satdump-anglespeed-handler-test)
endif()

# libpredict is C. Match its separate rounding in the C++ observation transform,
# even with -march=native on an FMA-capable host.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
    set_property(SOURCE ${PROJECT_SOURCE_DIR}/src-core/common/tracking/obj_tracker/coord_system_rotator.cpp
                 APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=off)
endif()
