# ps3-pogue's program, inside RPCS3's build (patches/): RPCS3's core without its Qt interface, and this in the interface's place.
set(here ${CMAKE_CURRENT_LIST_DIR})
set(root ${CMAKE_CURRENT_SOURCE_DIR}) # rpcs3/

# Two of RPCS3's files draw its loading dialogs; progress.cpp has the same functions and shows them our way
get_target_property(files rpcs3_emu SOURCES)
list(FILTER files EXCLUDE REGEX "(/|^)(system_progress|shader_loading_dialog_native)\\.cpp$")
set_target_properties(rpcs3_emu PROPERTIES SOURCES "${files}")

set(POGUE_OVERLAY_DEMO OFF CACHE BOOL "" FORCE)
add_subdirectory(${PS3_POGUE_OVERLAY} pogue-overlay)
# (RPCS3's flags make an error of a function that never returns and doesn't say so, and its update has one)
target_compile_options(pogue-update PRIVATE -Wno-error=missing-noreturn)

file(GLOB sources CONFIGURE_DEPENDS ${here}/*.cpp)
add_executable(ps3-pogue ${sources} ${here}/names.c
    ${root}/rpcs3_version.cpp
    ${root}/stdafx.cpp
    ${root}/Input/product_info.cpp
    ${root}/Input/blob_detector.cpp
    ${root}/Input/ps_move_config.cpp
    ${root}/Input/ps_move_tracker.cpp)
target_include_directories(ps3-pogue PRIVATE ${here} ${root} ${CMAKE_SOURCE_DIR})
target_compile_definitions(ps3-pogue PRIVATE PS3_POGUE_VERSION="${PS3_POGUE_VERSION}")
# The list becomes part of the program as it is
set_source_files_properties(${here}/names.c PROPERTIES COMPILE_DEFINITIONS "NAMES_LIST=\"${here}/player_names.txt\"" COMPILE_OPTIONS -fno-lto
    OBJECT_DEPENDS ${here}/player_names.txt)
target_link_libraries(ps3-pogue PRIVATE rpcs3_emu pogue-overlay-sdl3 pogue-update
    3rdparty::zlib 3rdparty::libcurl 3rdparty::yaml-cpp 3rdparty::fusion X11::X11 rt ${CMAKE_DL_LIBS})
# (spu_code.cpp needs the number of the build)
target_link_options(ps3-pogue PRIVATE -Wl,--build-id=sha1 -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,--as-needed)

# RPCS3's own texts, which are in a file for Qt
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/texts/texts.inc
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/texts
    COMMAND ${Python3_EXECUTABLE} ${here}/texts.py ${root}/rpcs3qt/localized_emu.h > ${CMAKE_CURRENT_BINARY_DIR}/texts/texts.inc
    DEPENDS ${here}/texts.py ${root}/rpcs3qt/localized_emu.h)
target_sources(ps3-pogue PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/texts/texts.inc)
target_include_directories(ps3-pogue PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/texts)
