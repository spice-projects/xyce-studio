# shared domain core library: pure C++20, no window toolkit dependencies

# generate C++ code from the vendored KiCad API protos
set(KICAD_PROTO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/kicad/proto")
set(KICAD_PROTO_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/kicad-proto")

# compile the generated proto sources into a library
add_library(kicad-proto STATIC)
protobuf_generate(
    TARGET kicad-proto
    PROTOS
        "${KICAD_PROTO_DIR}/common/envelope.proto"
        "${KICAD_PROTO_DIR}/common/commands/base_commands.proto"
        "${KICAD_PROTO_DIR}/common/types/base_types.proto"
    IMPORT_DIRS "${KICAD_PROTO_DIR}"
    PROTOC_OUT_DIR "${KICAD_PROTO_OUT_DIR}"
)
target_include_directories(kicad-proto PUBLIC "${KICAD_PROTO_OUT_DIR}")
target_link_libraries(kicad-proto PUBLIC protobuf::libprotobuf)

if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(kicad-proto PRIVATE -Wno-invalid-offsetof)
endif()

# gather all core domain sources
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS "src/*.cpp")

# header-only library: pocketfft
find_path(POCKETFFT_INCLUDE_DIRS "pocketfft_hdronly.h")

# define xyce-core static library
add_library(xyce-core STATIC ${CORE_SOURCES})
add_library(xyce::core ALIAS xyce-core)

# the shared core publishes its sources and the standard it is written in to every consumer
target_include_directories(xyce-core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE ${POCKETFFT_INCLUDE_DIRS})
target_compile_features(xyce-core PUBLIC cxx_std_20)

# link the core dependencies and carry the shared compiler contract
target_link_libraries(xyce-core
    PUBLIC spdlog::spdlog nng::nng kicad-proto
    PRIVATE xyce-build-flags)
