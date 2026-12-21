# Unit tests of the Qt-free "core" headers (parsers, framers, buffers). They are plain
# executables that print ALL OK and exit 0, so they are registered with CTest and also show up
# in the Qt Creator "Tests" pane. They never link Qt and need no hardware.
#
# tools/jtagcore_test.cpp is not registered: it is a manual test that needs vendor BSDL files
# which are not kept in the repository (see tools/bsdl/README.md).

function(iwp_add_core_test name)
    cmake_parse_arguments(T "" "" "INCLUDES;OPTIONS" ${ARGN})
    add_executable(${name} ${name}.cpp)
    target_include_directories(${name} PRIVATE ${T_INCLUDES})
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4)
    else()
        target_compile_options(${name} PRIVATE -Wall -Wextra ${T_OPTIONS})
    endif()
    # Keep the test binaries out of bin/<config>, which is the shipped runtime tree.
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
                          AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)   # no Qt in these tests
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES PASS_REGULAR_EXPRESSION "ALL OK")
endfunction()

set(_root "${PROJECT_SOURCE_DIR}")

iwp_add_core_test(plotcore_test     INCLUDES "${_root}/sdk/src" OPTIONS -O2)
iwp_add_core_test(historycore_test  INCLUDES "${_root}/plugins/device/console")
iwp_add_core_test(seqmatch_test     INCLUDES "${_root}/plugins/device/console")
iwp_add_core_test(cancore_test      INCLUDES "${_root}/sdk/include" "${_root}/plugins/endpoint/canslcan")
iwp_add_core_test(modbuscore_test   INCLUDES "${_root}/sdk/include")
iwp_add_core_test(modbusmap_test    INCLUDES "${_root}/sdk/include" "${_root}/plugins/device/modbus")
iwp_add_core_test(mkscore_test      INCLUDES "${_root}/sdk/include" "${_root}/plugins/device/mksservo")
iwp_add_core_test(rp2040parse_test  INCLUDES "${_root}/plugins/device/rp2040")
iwp_add_core_test(jtagcables_test   INCLUDES "${_root}/plugins/device/jtag")
if(NOT WIN32)   # runs the sensor scripts in real POSIX shells (sh, bash) against fake sysfs files in /tmp
    iwp_add_core_test(hwmoncore_test INCLUDES "${_root}/plugins/device/hwmon")
endif()
iwp_add_core_test(ut61core_test     INCLUDES "${_root}/plugins/device/ut61eplus")
