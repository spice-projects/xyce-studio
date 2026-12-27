# the unit test suite; the tree's standard and project scope come from the root

find_package(GTest CONFIG REQUIRED)

file(GLOB_RECURSE TEST_FILES "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

# the portable helpers beside the suite are test executables, not test translation units
list(FILTER TEST_FILES EXCLUDE REGEX "/support/[^/]+[.]cpp$")

# the domain and studio tests share one binary, which links the studio library for the application code
add_executable(xyce-studio-tests ${TEST_FILES})

# depend on the generated proto sources before building
add_dependencies(xyce-studio-tests kicad-proto)

# link the studio library, which brings the studio and domain headers, the toolkit, the compiler contract and its dependencies, plus gtest
target_link_libraries(xyce-studio-tests PRIVATE xyce::studio xyce::core xyce::probe GTest::gtest_main)

# the instrumented presets run the suite under a collector, which makes wall-clock budgets meaningless
if(XYCE_COVERAGE)
    target_compile_definitions(xyce-studio-tests PRIVATE XYCE_COVERAGE=1)
endif()

# the ui scenarios launch a portable simulator instead of a posix shell script
add_executable(fake-xyce "${CMAKE_CURRENT_SOURCE_DIR}/support/fake_xyce.cpp")
target_link_libraries(fake-xyce PRIVATE xyce-build-flags)
set_target_properties(fake-xyce PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
add_dependencies(xyce-studio-tests fake-xyce)

# the headless KiCad integration probe connects to kicad-cli api-server through the production session code
add_executable(kicad-api-probe "${CMAKE_CURRENT_SOURCE_DIR}/support/kicad_api_probe.cpp")
target_link_libraries(kicad-api-probe PRIVATE xyce::core)
add_dependencies(xyce-studio-tests kicad-api-probe)

# the headless KiCad integration test runs only when a kicad-cli with api-server is installed
find_package(Python3 COMPONENTS Interpreter QUIET)
find_program(KICAD_CLI_EXECUTABLE NAMES kicad-cli HINTS "/Applications/KiCad/KiCad.app/Contents/MacOS")
if(Python3_Interpreter_FOUND AND KICAD_CLI_EXECUTABLE)
    execute_process(COMMAND "${KICAD_CLI_EXECUTABLE}" api-server --help RESULT_VARIABLE KICAD_API_SERVER_RESULT OUTPUT_QUIET ERROR_QUIET)
    if(KICAD_API_SERVER_RESULT EQUAL 0)
        add_test(NAME kicad-api-server COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/kicad/kicad_api_server_test.py")
        set_tests_properties(kicad-api-server PROPERTIES ENVIRONMENT "XYCE_KICAD_API_PROBE=$<TARGET_FILE:kicad-api-probe>;XYCE_KICAD_CLI=${KICAD_CLI_EXECUTABLE};XYCE_KICAD_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/kicad/fixtures/divider")
    endif()
endif()

# auto-discover Gtests as Ctests, which the root has already enabled
include(GoogleTest)
gtest_discover_tests(xyce-studio-tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 900)
