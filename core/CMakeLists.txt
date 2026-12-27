# shared domain core library: pure C++20, no window toolkit dependencies

# generate C++ code from the vendored KiCad API protos
set(KICAD_PROTO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/kicad/proto")
set(KICAD_PROTO_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/kicad-proto")

# compile the generated proto sources into a library
add_library(kicad-proto STATIC)
protobuf_generate(
    TARGET kicad-proto
    PROTOS
        "${KICAD_PROTO_DIR}/board/board_types.proto"
        "${KICAD_PROTO_DIR}/common/envelope.proto"
        "${KICAD_PROTO_DIR}/common/tasks.proto"
        "${KICAD_PROTO_DIR}/common/commands/annotation_commands.proto"
        "${KICAD_PROTO_DIR}/common/commands/base_commands.proto"
        "${KICAD_PROTO_DIR}/common/commands/editor_commands.proto"
        "${KICAD_PROTO_DIR}/common/commands/library_commands.proto"
        "${KICAD_PROTO_DIR}/common/commands/project_commands.proto"
        "${KICAD_PROTO_DIR}/common/commands/variant_commands.proto"
        "${KICAD_PROTO_DIR}/common/types/base_types.proto"
        "${KICAD_PROTO_DIR}/common/types/embedded_files.proto"
        "${KICAD_PROTO_DIR}/common/types/enums.proto"
        "${KICAD_PROTO_DIR}/common/types/jobs.proto"
        "${KICAD_PROTO_DIR}/common/types/library_types.proto"
        "${KICAD_PROTO_DIR}/common/types/project_settings.proto"
        "${KICAD_PROTO_DIR}/common/types/variants.proto"
        "${KICAD_PROTO_DIR}/common/types/wizards.proto"
        "${KICAD_PROTO_DIR}/schematic/schematic_commands.proto"
        "${KICAD_PROTO_DIR}/schematic/schematic_jobs.proto"
        "${KICAD_PROTO_DIR}/schematic/schematic_rules.proto"
        "${KICAD_PROTO_DIR}/schematic/schematic_tasks.proto"
        "${KICAD_PROTO_DIR}/schematic/schematic_types.proto"
    IMPORT_DIRS "${KICAD_PROTO_DIR}"
    PROTOC_OUT_DIR "${KICAD_PROTO_OUT_DIR}"
)
# the generated protobuf headers are compiler output, so their own diagnostics stay out of the project build
target_include_directories(kicad-proto SYSTEM PUBLIC "${KICAD_PROTO_OUT_DIR}")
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

# the header-only transform warns from its inlined iterators at -O3 under gcc, which is a false positive
# in the vendored code rather than a read the caller forgets, so the translation unit that includes it opts out
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties("src/dsp/fft.cpp" PROPERTIES COMPILE_OPTIONS "-Wno-maybe-uninitialized")
endif()

# the shared core publishes its sources and the standard it is written in to every consumer
target_include_directories(xyce-core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE ${POCKETFFT_INCLUDE_DIRS})
target_compile_features(xyce-core PUBLIC cxx_std_20)

# link the core dependencies and carry the shared compiler contract
target_link_libraries(xyce-core
    PUBLIC spdlog::spdlog nng::nng kicad-proto
    PRIVATE xyce-build-flags)
