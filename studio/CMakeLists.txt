if(ALBOR_LOCAL_SOURCE_DIR)
    # the checkout is a development configuration, so it links the dev runtime
    set(ALBOR_DEV ON CACHE BOOL "" FORCE)
    # the automation host may never exist in a release link, which albor rejects at configure time
    if(CMAKE_BUILD_TYPE MATCHES "^Debug$")
        set(ALBOR_AUTOMATION ON CACHE BOOL "" FORCE)
    else()
        set(ALBOR_AUTOMATION OFF CACHE BOOL "" FORCE)
    endif()
    # the framework's own suites, examples and reference renderers are not part of the application build
    set(ALBOR_TESTS OFF CACHE BOOL "" FORCE)
    set(ALBOR_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${ALBOR_LOCAL_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/albor" EXCLUDE_FROM_ALL)
else()
    find_package(albor CONFIG REQUIRED)
endif()

# a build without the umbrella links no window, so the platform has to name its renderer instead of failing later
if(NOT TARGET albor)
    message(FATAL_ERROR "the albor umbrella is missing on this platform; link the renderer-specific target explicitly")
endif()

file(GLOB_RECURSE STUDIO_CPP_SOURCES CONFIGURE_DEPENDS "src/*.cpp")

# the entry point stays with the executable, so the library carries every other unit
list(FILTER STUDIO_CPP_SOURCES EXCLUDE REGEX "/src/main[.]cpp$")

# the studio library owns the application code, which the executable and the unit tests share
add_library(xyce-studio-lib STATIC ${STUDIO_CPP_SOURCES})

# the library is consumed under the same namespace as the domain core
add_library(xyce::studio ALIAS xyce-studio-lib)

# the studio tree publishes its source root and standard to every consumer
target_include_directories(xyce-studio-lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

# the library publishes the standard it is written in, which is also the one the framework exposes
target_compile_features(xyce-studio-lib PUBLIC cxx_std_20)

# the studio tree carries the shared compiler contract for the library and its consumers
target_link_libraries(xyce-studio-lib PUBLIC xyce-build-flags)

# the automation host has no pointer command, so the dev build exposes a press trigger for click scenarios
if(ALBOR_AUTOMATION)
    target_compile_definitions(xyce-studio-lib PUBLIC XYCE_STUDIO_AUTOMATION=1)
endif()

# the embedded font registration must be declared before any .ui component,
# because the generated facades are checked against the same face list.
albor_build_font_assets(xyce-studio-lib
    DEFAULT Inter
    FONTS
        Inter regular "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf"
        Inter semibold "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-SemiBold.ttf"
        "JetBrains Mono" regular "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/JetBrainsMono-Regular.ttf"
)

# the window icon and the reverse-DNS identity travel with the library, so the composition root applies the build's values
albor_build_icon_assets(xyce-studio-lib
    APP_ID com.github.spice-projects.xyce-studio
    ICONS
        16 "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app-16.png"
        32 "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app-32.png"
        48 "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app-48.png"
        64 "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/app-64.png"
)

# the views live under one directory, and the analysis components share one manifest
set(STUDIO_VIEWS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/views")
set(SIMULATION_MANIFEST "${STUDIO_VIEWS_DIR}/simulation_parameters/simulation_ui.manifest")

# declare one ui component of the studio library, with its path relative to the views directory
function(xyce_studio_ui_component component)
    albor_build_ui_component(xyce-studio-lib "${STUDIO_VIEWS_DIR}/${component}.ui" ${ARGN})
endfunction()

# the shared analysis rows generate first, because the panels compile against their headers
albor_build_native_record(xyce-studio-lib "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/form_label)
xyce_studio_ui_component(simulation_parameters/ground_replace_row)
xyce_studio_ui_component(simulation_parameters/sweep_mode_row IMPORTS "form_label.ui")
xyce_studio_ui_component(simulation_parameters/ic_section)
xyce_studio_ui_component(simulation_parameters/measure_section)
xyce_studio_ui_component(simulation_parameters/print_section IMPORTS "form_label.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/option_row_editor --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/option_package_card IMPORTS "option_row_editor.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/pce_row_editor IMPORTS "form_label.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/pce_section IMPORTS "pce_row_editor.ui" "print_section.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/dc_sweep_row_editor IMPORTS "form_label.ui" --manifest "${SIMULATION_MANIFEST}")

# the analysis panels generate next, each importing the shared rows it uses
xyce_studio_ui_component(simulation_parameters/transient_parameters_panel IMPORTS "form_label.ui" "ground_replace_row.ui" "ic_section.ui" "measure_section.ui" "option_package_card.ui" "pce_section.ui" "print_section.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/dc_parameters_panel IMPORTS "dc_sweep_row_editor.ui" "form_label.ui" "ground_replace_row.ui" "ic_section.ui" "measure_section.ui" "option_package_card.ui" "pce_section.ui" "print_section.ui" "sweep_mode_row.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/ac_parameters_panel IMPORTS "form_label.ui" "ground_replace_row.ui" "measure_section.ui" "option_package_card.ui" "print_section.ui" "sweep_mode_row.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/op_parameters_panel IMPORTS "form_label.ui" "ground_replace_row.ui" "ic_section.ui" "option_package_card.ui" "print_section.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/noise_parameters_panel IMPORTS "form_label.ui" "ground_replace_row.ui" "measure_section.ui" "print_section.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/hb_parameters_panel IMPORTS "form_label.ui" "ground_replace_row.ui" "print_section.ui" --manifest "${SIMULATION_MANIFEST}")
xyce_studio_ui_component(simulation_parameters/lin_parameters_panel IMPORTS "form_label.ui" "ground_replace_row.ui" "print_section.ui" "sweep_mode_row.ui" --manifest "${SIMULATION_MANIFEST}")

# the window and dialogs complete the component set
xyce_studio_ui_component(main_window/main_window)
xyce_studio_ui_component(charts/add_plot_dialog)
xyce_studio_ui_component(charts/step_tool_dialog)
xyce_studio_ui_component(charts/fft_dialog)
xyce_studio_ui_component(options/options_dialog)
xyce_studio_ui_component(plugin_config/plugin_config_dialog)
xyce_studio_ui_component(simulation_parameters/simulation_parameters_dialog IMPORTS "transient_parameters_panel.ui" "dc_parameters_panel.ui" "ac_parameters_panel.ui" "op_parameters_panel.ui" "noise_parameters_panel.ui" "hb_parameters_panel.ui" "lin_parameters_panel.ui" --manifest "${SIMULATION_MANIFEST}")

# the component generator writes its own arithmetic, so its units are held to the compiler's default warnings on gcc and clang
if(NOT MSVC)
    get_target_property(xyce_studio_sources xyce-studio-lib SOURCES)
    list(FILTER xyce_studio_sources INCLUDE REGEX "^${CMAKE_BINARY_DIR}/generated/")
    if(xyce_studio_sources)
        set_source_files_properties(${xyce_studio_sources} PROPERTIES COMPILE_OPTIONS "-w")
    endif()
endif()

# the umbrella follows the dev runtime so single-pass linkers resolve the widget references it brings in
target_link_libraries(xyce-studio-lib PUBLIC xyce::core albor)

# the entry point is platform specific, so the suffix names the file the host compiles
set(STUDIO_ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
if(WIN32)
    set(STUDIO_ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/main.win32.c++")
endif()

# the executable carries the entry point and links the library every other unit belongs to
add_executable(xyce-studio "${STUDIO_ENTRY_SOURCE}")
target_link_libraries(xyce-studio PRIVATE xyce::studio)

# the Linux package ships its shared libraries beside the executable, so the
# loader must search that directory and inherit it for transitive lookups
if(UNIX AND NOT APPLE)
    set_target_properties(xyce-studio PROPERTIES INSTALL_RPATH "$ORIGIN")
    # legacy DT_RPATH instead of DT_RUNPATH (--disable-new-dtags): an executable's
    # RPATH is consulted for transitive lookups too, while its RUNPATH is not. the
    # bundled libraries carry no rpath of their own, so without this their deps are
    # resolved from the host instead of from the copies shipped beside the executable.
    set_target_properties(xyce-studio PROPERTIES BUILD_RPATH "$ORIGIN")
    target_link_options(xyce-studio PRIVATE "LINKER:--disable-new-dtags")
endif()

# windows runs the application as a native window process, so no console opens beside the shell
if(WIN32)
    set_target_properties(xyce-studio PROPERTIES WIN32_EXECUTABLE ON)
    target_link_libraries(xyce-studio PRIVATE shell32)
    # the executable carries the file icon Explorer shows, which the framework cannot set at runtime
    target_sources(xyce-studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.rc")
    # the resource compiler resolves the icon beside the script it names
    target_include_directories(xyce-studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets")
endif()

# the dev runtime carries the automation host when ALBOR_AUTOMATION is on, which
# is what makes the real application drivable by the UI scenarios.
if(ALBOR_LOCAL_SOURCE_DIR)
    target_link_libraries(xyce-studio PRIVATE albor-devrt-auto)
endif()

set_target_properties(xyce-studio PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# runtime dependency gathering for CI packaging: install with
# `cmake --install .build-release --component RuntimeDeps --prefix .build-release`
# copies every transitively linked shared library into artifacts/ beside the executable
if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()
# artifacts/ lives inside the build tree that CI restores from actions/cache, so wipe
# stale output before installing the libraries produced by this build
install(CODE [[file(REMOVE_RECURSE "${CMAKE_INSTALL_PREFIX}/artifacts")]] COMPONENT RuntimeDeps)
install(TARGETS xyce-studio
    RUNTIME_DEPENDENCY_SET xyce-studio-deps
    RUNTIME DESTINATION artifacts COMPONENT RuntimeDeps
    BUNDLE DESTINATION artifacts COMPONENT RuntimeDeps
)

# directories searched by the runtime dependency walk below
set(XYCE_RUNTIME_DEPENDENCY_DIRS
    $<TARGET_FILE_DIR:xyce-studio>
    ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin
    ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib
)

if(WIN32)
    # app-local c++ runtime: msvcp140/vcruntime140(_1) are neither inbox (like
    # the api-ms-win-crt ucrt forwarders) nor part of vcpkg. the walk resolves
    # them against the excluded system dirs (and drops them via the exclude
    # regexes), so install them explicitly instead: search next to the
    # compiler/linker (the toolchain bin dir ships them) and in the msvc
    # redistributable. app-local deployment of the c++ runtime is explicitly
    # permitted by the visual studio license.
    set(XYCE_APPLOCAL_CRT_DLLS "")
    foreach(XYCE_CRT_TOOL IN ITEMS "${CMAKE_CXX_COMPILER}" "${CMAKE_LINKER}")
        get_filename_component(XYCE_CRT_TOOL_DIR "${XYCE_CRT_TOOL}" DIRECTORY)
        if(XYCE_CRT_TOOL_DIR)
            file(GLOB XYCE_CRT_TOOL_DLLS "${XYCE_CRT_TOOL_DIR}/msvcp140*.dll" "${XYCE_CRT_TOOL_DIR}/vcruntime140*.dll")
            list(APPEND XYCE_APPLOCAL_CRT_DLLS ${XYCE_CRT_TOOL_DLLS})
        endif()
    endforeach()
    if(DEFINED ENV{VCToolsRedistDir})
        file(GLOB XYCE_CRT_REDIST_DLLS "$ENV{VCToolsRedistDir}x64/Microsoft.VC*/CRT/msvcp140*.dll" "$ENV{VCToolsRedistDir}x64/Microsoft.VC*/CRT/vcruntime140*.dll")
        list(APPEND XYCE_APPLOCAL_CRT_DLLS ${XYCE_CRT_REDIST_DLLS})
    endif()
    list(REMOVE_DUPLICATES XYCE_APPLOCAL_CRT_DLLS)
    # fail loudly instead of silently shipping a package that dies on a clean
    # machine with "vcruntime140.dll was not found"
    if(NOT XYCE_APPLOCAL_CRT_DLLS)
        message(FATAL_ERROR "windows: app-local c++ runtime dlls (msvcp140/vcruntime140) not found next to the compiler/linker or in VCToolsRedistDir; the packaged app would not run without the vc++ redistributable")
    endif()
    install(FILES ${XYCE_APPLOCAL_CRT_DLLS} DESTINATION artifacts COMPONENT RuntimeDeps)
endif()

# system directories belong to the host on apple and windows, while linux bundles its non-glibc dependencies beside the executable
set(XYCE_RUNTIME_DEPENDENCY_POST_EXCLUDE_REGEXES)
if(APPLE)
    list(APPEND XYCE_RUNTIME_DEPENDENCY_POST_EXCLUDE_REGEXES [[^/System]] [[^/usr/lib]])
elseif(WIN32)
    list(APPEND XYCE_RUNTIME_DEPENDENCY_POST_EXCLUDE_REGEXES [[^([A-Za-z]:)?[\\/][Ww][Ii][Nn][Dd][Oo][Ww][Ss][\\/].*]])
endif()

install(RUNTIME_DEPENDENCY_SET xyce-studio-deps
    DIRECTORIES ${XYCE_RUNTIME_DEPENDENCY_DIRS}
    PRE_EXCLUDE_REGEXES
        [[api-ms-.*]]
        [[ext-ms-.*]]
        [[vcruntime.*]]
        [[msvcp.*]]
        [[ucrtbase.*]]
        # glibc and libwayland-client belong to the host, because host vulkan ICDs link the wayland client and require its ABI
        [[libc\.so\..*]]
        [[libm\.so\..*]]
        [[libmvec\.so\..*]]
        [[ld-linux-.*\.so\..*]]
        [[libpthread\.so\..*]]
        [[libdl\.so\..*]]
        [[librt\.so\..*]]
        [[libresolv\.so\..*]]
        [[libutil\.so\..*]]
        [[libanl\.so\..*]]
        [[libwayland-client\.so\..*]]
    POST_EXCLUDE_REGEXES ${XYCE_RUNTIME_DEPENDENCY_POST_EXCLUDE_REGEXES}
    RUNTIME DESTINATION artifacts COMPONENT RuntimeDeps
    LIBRARY DESTINATION artifacts COMPONENT RuntimeDeps
    FRAMEWORK DESTINATION artifacts COMPONENT RuntimeDeps
)
