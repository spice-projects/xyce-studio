# the unit test suite; the tree's standard and project scope come from the root

find_package(GTest CONFIG REQUIRED)

file(GLOB_RECURSE TEST_FILES "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

# the portable fake simulator is a helper executable the ui scenarios launch, not a test translation unit
list(FILTER TEST_FILES EXCLUDE REGEX "/support/fake_xyce[.]cpp$")

# the domain and studio tests share one binary, which links the studio library for the application code
add_executable(xyce-studio-tests ${TEST_FILES})

# depend on the generated proto sources before building
add_dependencies(xyce-studio-tests kicad-proto)

# link the studio library, which brings the studio and domain headers, the toolkit, the compiler contract and its dependencies, plus gtest
target_link_libraries(xyce-studio-tests PRIVATE xyce::studio xyce::core GTest::gtest_main)

# the instrumented presets run the suite under a collector, which makes wall-clock budgets meaningless
if(XYCE_COVERAGE)
    target_compile_definitions(xyce-studio-tests PRIVATE XYCE_COVERAGE=1)
endif()

# the ui scenarios launch a portable simulator instead of a posix shell script
add_executable(fake-xyce "${CMAKE_CURRENT_SOURCE_DIR}/support/fake_xyce.cpp")
target_link_libraries(fake-xyce PRIVATE xyce-build-flags)
set_target_properties(fake-xyce PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
add_dependencies(xyce-studio-tests fake-xyce)

# auto-discover Gtests as Ctests, which the root has already enabled
include(GoogleTest)
gtest_discover_tests(xyce-studio-tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 900)
