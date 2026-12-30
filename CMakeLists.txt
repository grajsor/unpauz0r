cmake_minimum_required(VERSION 3.25)
project(unpauz0r VERSION 1.5.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static runtime, so users have nothing extra to install: /MTd in Debug, /MT in Release.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Release has a PDB too, so that the crash lines in debug.log can be turned into function names.
# Keep it for each exe that is handed out. The exe does not need it and only holds its file name.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT ProgramDatabase)
add_link_options("$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>"
    "$<$<CONFIG:Release>:/PDBALTPATH:$<TARGET_PROPERTY:NAME>.pdb>")

add_compile_options(/W4 /WX /utf-8 /permissive- /MP)
# Fast rather than small, as the user prefers. The linker sees all of the program at once.
add_compile_options("$<$<CONFIG:Release>:/Gw>")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
# Always all of it: when the linker only redid what had changed, it once made a program in which
# exceptions crashed (core_tests, 2026-12-28). The same source linked anew was right.
add_link_options("$<$<CONFIG:Release>:/LTCG>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

add_library(core STATIC
    src/core/anti_cheat.cpp
    src/core/anti_cheat.h
    src/core/covers.cpp
    src/core/covers.h
    src/core/data_file.cpp
    src/core/data_file.h
    src/core/discovery.cpp
    src/core/discovery.h
    src/core/engine.cpp
    src/core/engine.h
    src/core/focus.cpp
    src/core/focus.h
    src/core/game_finder.cpp
    src/core/game_finder.h
    src/core/game_helper.cpp
    src/core/game_helper.h
    src/core/game_path.cpp
    src/core/game_path.h
    src/core/game_window.cpp
    src/core/game_window.h
    src/core/journal.cpp
    src/core/journal.h
    src/core/json_shape.h
    src/core/log.cpp
    src/core/log.h
    src/core/monitors.cpp
    src/core/monitors.h
    src/core/battery.cpp
    src/core/battery.h
    src/core/pad.cpp
    src/core/pad.h
    src/core/process.cpp
    src/core/process.h
    src/core/scaling.cpp
    src/core/scaling.h
    src/core/secret.cpp
    src/core/secret.h
    src/core/shortcut.cpp
    src/core/shortcut.h
    src/core/sound.cpp
    src/core/sound.h
    src/core/steam.cpp
    src/core/steam.h
    src/core/store.cpp
    src/core/store.h
    src/core/web.cpp
    src/core/web.h
)
target_include_directories(core PUBLIC src)
target_include_directories(core SYSTEM PUBLIC third_party)
target_link_libraries(core PUBLIC advapi32 cfgmgr32 crypt32 dwmapi hid ole32 runtimeobject shcore version
    winhttp)

# Loaded into games, so it uses nothing of the rest. Its name has a number in it: a game keeps the
# file open, and an update must not have to replace it. It is not the version of unpauz0r, as Windows
# only has room for a few names of such files until it is restarted. So whenever one of these sources
# changes, raise the number and set the hash that the message below tells.
set(HELPER_NUMBER 1)
set(HELPER_HASH 65ef78cb0527b5d2bc2ddc259e35df4dec52bd36e1ecf318d30085471f6065b3)
set(HELPER_SOURCES src/helper/helper.cpp src/helper/helper.rc src/helper/protocol.h)
set(helper_text "")
foreach(source IN LISTS HELPER_SOURCES)
    file(READ "${source}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    string(APPEND helper_text "${text}")
endforeach()
string(SHA256 helper_hash "${helper_text}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HELPER_SOURCES})
if(NOT helper_hash STREQUAL HELPER_HASH)
    message(FATAL_ERROR "The helper has changed. Raise HELPER_NUMBER, which is ${HELPER_NUMBER}, if "
        "that one has been handed out, and set HELPER_HASH to ${helper_hash}")
endif()
set(HELPER_NAME "gz_helper_${HELPER_NUMBER}")
configure_file(src/helper/version.h.in "${CMAKE_BINARY_DIR}/generated/helper_version.h" @ONLY)
add_library(gz_helper SHARED ${HELPER_SOURCES})
set_target_properties(gz_helper PROPERTIES OUTPUT_NAME "${HELPER_NAME}")
target_include_directories(gz_helper PRIVATE src "${CMAKE_BINARY_DIR}/generated")
target_compile_definitions(core PRIVATE GZ_HELPER_FILE=L"${HELPER_NAME}.dll")
add_dependencies(core gz_helper)

# The look: colours, painting and controls. Knows nothing of games.
add_library(ui STATIC
    src/ui/battery.cpp
    src/ui/battery.h
    src/ui/card.cpp
    src/ui/card.h
    src/ui/controls.cpp
    src/ui/controls.h
    src/ui/view.cpp
    src/ui/view.h
    src/ui/frame.cpp
    src/ui/frame.h
    src/ui/game_list.cpp
    src/ui/game_list.h
    src/ui/launcher_question.h
    src/ui/launcher_view.cpp
    src/ui/launcher_view.h
    src/ui/menu.cpp
    src/ui/menu.h
    src/ui/modal.cpp
    src/ui/modal.h
    src/ui/note.cpp
    src/ui/note.h
    src/ui/paint.cpp
    src/ui/picture.cpp
    src/ui/paint.h
    src/ui/scroll_bar.cpp
    src/ui/scroll_bar.h
    src/ui/splitter.cpp
    src/ui/splitter.h
    src/ui/table.cpp
    src/ui/table.h
    src/ui/theme.cpp
    src/ui/theme.h
    src/ui/tone.h
    src/ui/window_object.h
)
target_link_libraries(ui PUBLIC core comctl32 gdiplus msimg32 oleacc shlwapi uxtheme)

# The parts of the app that need no window, so that they can be tested.
add_library(app_logic STATIC
    src/app/autostart.cpp
    src/app/autostart.h
    src/app/cover_finder.cpp
    src/app/cover_finder.h
    src/app/elevation.cpp
    src/app/elevation.h
    src/app/found_list.cpp
    src/app/found_list.h
    src/app/game_actions.cpp
    src/app/game_actions.h
    src/app/game_files.cpp
    src/app/game_files.h
    src/app/game_starter.cpp
    src/app/game_starter.h
    src/app/icons.cpp
    src/app/icons.h
    src/app/keeper.cpp
    src/app/keeper.h
    src/app/keeper_rules.cpp
    src/app/keeper_rules.h
    src/app/launcher.cpp
    src/app/launcher.h
    src/app/launcher_control.cpp
    src/app/launcher_control.h
    src/app/main_layout.cpp
    src/app/main_layout.h
    src/app/maintenance.cpp
    src/app/mass_move.cpp
    src/app/mass_move.h
    src/app/monitors_layout.cpp
    src/app/monitors_layout.h
    src/app/move_control.cpp
    src/app/move_control.h
    src/app/output_list.cpp
    src/app/output_list.h
    src/app/output_picker.cpp
    src/app/output_picker.h
    src/app/maintenance.h
    src/app/scan_log.cpp
    src/app/scan_log.h
    src/app/scanner.cpp
    src/app/scanner.h
    src/app/settings_control.cpp
    src/app/settings_control.h
    src/app/shell.cpp
    src/app/shell.h
    src/app/single_instance.cpp
    src/app/single_instance.h
    src/app/view_model.cpp
    src/app/view_model.h
)
target_link_libraries(app_logic PUBLIC core ui ole32 oleaut32 shell32 shlwapi taskschd wtsapi32)

# The commit is looked up at each build, not only when CMake runs.
find_package(Git QUIET)
set(GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
add_custom_target(git_commit
    COMMAND "${CMAKE_COMMAND}" "-DGIT=${GIT_EXECUTABLE}" "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
        "-DOUTPUT=${GENERATED_DIR}/git_commit.h" -P "${CMAKE_SOURCE_DIR}/cmake/git_commit.cmake"
    BYPRODUCTS "${GENERATED_DIR}/git_commit.h"
    COMMENT "Looking up the git commit"
    VERBATIM
)

add_executable(unpauz0r WIN32
    src/app/app.rc
    src/app/choose_file.cpp
    src/app/choose_file.h
    src/app/control_ids.h
    src/app/cover_window.cpp
    src/app/cover_window.h
    src/app/add_view.cpp
    src/app/add_view.h
    src/app/main.cpp
    src/app/main_window.cpp
    src/app/main_window.h
    src/app/monitors_view.cpp
    src/app/monitors_view.h
    src/app/page_control.cpp
    src/app/page_control.h
    src/app/page_view.cpp
    src/app/page_view.h
    src/app/resource.h
    src/app/settings_view.cpp
    src/app/settings_view.h
    src/app/start_log.cpp
    src/app/start_log.h
    src/app/tray.cpp
    src/app/tray.h
)
target_link_libraries(unpauz0r PRIVATE app_logic comctl32 uxtheme)
add_dependencies(unpauz0r git_commit)
target_include_directories(unpauz0r PRIVATE "${GENERATED_DIR}")
target_compile_definitions(unpauz0r PRIVATE GZ_VERSION=L"${PROJECT_VERSION}")
# For #include in app.rc.
configure_file(src/app/version.h.in "${GENERATED_DIR}/version.h" @ONLY)
set_source_files_properties(src/app/app.rc PROPERTIES INCLUDE_DIRECTORIES
    "${CMAKE_SOURCE_DIR}/src;${GENERATED_DIR}")
# app.rc embeds app.manifest. Without this the linker would add a second manifest.
target_link_options(unpauz0r PRIVATE /MANIFEST:NO)

# The installer, only if Inno Setup is there. "test_setup" makes one that needs no administrator and
# has its own identity, for testing.
find_program(ISCC ISCC PATHS "$ENV{LOCALAPPDATA}/Programs/Inno Setup 6"
    "$ENV{ProgramFiles}/Inno Setup 6" "$ENV{ProgramFiles\(x86\)}/Inno Setup 6")
if(ISCC)
    function(add_setup target)
        add_custom_target(${target}
            COMMAND "${ISCC}" /Qp ${ARGN} "/DVersion=${PROJECT_VERSION}"
                "/DExe=$<SHELL_PATH:$<TARGET_FILE:unpauz0r>>"
                "/DHelper=$<SHELL_PATH:$<TARGET_FILE:gz_helper>>"
                "/DIcon=$<SHELL_PATH:${CMAKE_SOURCE_DIR}/src/app/app.ico>"
                "/DOutputDir=$<SHELL_PATH:${CMAKE_BINARY_DIR}/setup>"
                "$<SHELL_PATH:${CMAKE_SOURCE_DIR}/installer/unpauz0r.iss>"
            DEPENDS unpauz0r gz_helper SOURCES installer/unpauz0r.iss VERBATIM)
    endfunction()
    add_setup(setup)
    add_setup(test_setup /DTestSetup)
endif()

enable_testing()

# Shows each control in each state, to be looked at. Not in the setup.
add_executable(ui_gallery WIN32 tests/gallery.cpp)
target_link_libraries(ui_gallery PRIVATE ui)

add_executable(core_tests
    tests/test_main.cpp
    tests/anti_cheat_test.cpp
    tests/autostart_test.cpp
    tests/covers_test.cpp
    tests/discovery_test.cpp
    tests/dummy_window.cpp
    tests/dummy_window.h
    tests/elevation_test.cpp
    tests/engine_test.cpp
    tests/focus_test.cpp
    tests/found_list_test.cpp
    tests/game_actions_test.cpp
    tests/game_files_test.cpp
    tests/game_finder_test.cpp
    tests/game_helper_test.cpp
    tests/game_path_test.cpp
    tests/game_starter_test.cpp
    tests/game_window_test.cpp
    tests/icons_test.cpp
    tests/journal_test.cpp
    tests/keeper_rules_test.cpp
    tests/keeper_test.cpp
    tests/hidden_desktop.h
    tests/launcher_control_test.cpp
    tests/launcher_test.cpp
    tests/log_test.cpp
    tests/main_layout_test.cpp
    tests/maintenance_test.cpp
    tests/mass_move_test.cpp
    tests/monitors_layout_test.cpp
    tests/monitors_test.cpp
    tests/move_control_test.cpp
    tests/output_list_test.cpp
    tests/battery_test.cpp
    tests/pad_test.cpp
    tests/process_test.cpp
    tests/scaling_test.cpp
    tests/scanner_test.cpp
    tests/settings_control_test.cpp
    tests/shortcut_test.cpp
    tests/sound_test.cpp
    tests/single_instance_test.cpp
    tests/steam_test.cpp
    tests/store_test.cpp
    tests/temp_dir.h
    tests/theme_test.cpp
    tests/ui_test.cpp
    tests/view_model_test.cpp
)
target_link_libraries(core_tests PRIVATE app_logic ws2_32)

# Files with the description of a game, in folder "described" beside the tests. Made by the build, as
# virus scanners do not like a program that writes such files itself. `table` is the language and
# code page the text is stored under. `translation` is what the file lists, if anything.
function(add_described name description table)
    set(DESCRIPTION "${description}")
    set(TABLE "${table}")
    set(TRANSLATION "")
    if(ARGC GREATER 3)
        set(TRANSLATION "    BLOCK \"VarFileInfo\"\n    BEGIN\n        VALUE \"Translation\", ${ARGV3}\n    END")
    endif()
    set(rc "${CMAKE_BINARY_DIR}/described/${name}.rc")
    configure_file(tests/described/described.rc.in "${rc}" @ONLY)
    add_library(described_${name} MODULE "${rc}")
    set_target_properties(described_${name} PROPERTIES LINKER_LANGUAGE CXX OUTPUT_NAME "${name}"
        LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:core_tests>/described")
    target_link_options(described_${name} PRIVATE /NOENTRY /MANIFEST:NO /DEBUG:NONE)
    add_dependencies(core_tests described_${name})
endfunction()
add_described(first "First Name" 041D04B0 "0x041D, 0x04B0")
add_described(real "Real Name" 041D04B0 "0x041D, 0x04B0")
add_described(swedish " Åäö: The Game " 041D04B0 "0x041D, 0x04B0")
add_described(empty "" 041D04B0 "0x041D, 0x04B0")
add_described(blank " \\t\\x00A0 " 041D04B0 "0x041D, 0x04B0")
add_described(missing "Missing" 040904B0)
add_described(wrong "Wrong" 040904B0 "0x041D, 0x04B0")
add_described(missing_1252 "Missing 1252" 040904E4)
# The same way, one that holds what the starter of an Unreal game does.
add_library(starter MODULE tests/described/starter.rc)
set_target_properties(starter PROPERTIES LINKER_LANGUAGE CXX
    LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:core_tests>/described")
target_link_options(starter PRIVATE /NOENTRY /MANIFEST:NO /DEBUG:NONE)
add_dependencies(core_tests starter)

# In parts that run side by side, by source file. The last part is all that no other part names, so
# that no test can be forgotten.
set(PART_FILES)
function(add_test_part name)
    list(TRANSFORM ARGN PREPEND "*")
    list(JOIN ARGN "," files)
    add_test(NAME ${name} COMMAND core_tests "-sf=${files}")
    set(PART_FILES ${PART_FILES} ${ARGN} PARENT_SCOPE)
endfunction()
add_test_part(log log_test.cpp)
add_test_part(scanner scanner_test.cpp)
add_test_part(desktop discovery_test.cpp)  # Shows windows.
add_test_part(game_window focus_test.cpp game_helper_test.cpp game_window_test.cpp)
# These wait a lot, so they run in several parts too.
list(APPEND PART_FILES "*keeper_test.cpp")
add_test(NAME keeper_1 COMMAND core_tests "-sf=*keeper_test.cpp" --last=10)
add_test(NAME keeper_2 COMMAND core_tests "-sf=*keeper_test.cpp" --first=11 --last=19)
add_test(NAME keeper_3 COMMAND core_tests "-sf=*keeper_test.cpp" --first=20 --last=27)
add_test(NAME keeper_4 COMMAND core_tests "-sf=*keeper_test.cpp" --first=28 --last=30)
add_test(NAME keeper_5 COMMAND core_tests "-sf=*keeper_test.cpp" --first=31 --last=43)
add_test(NAME keeper_6 COMMAND core_tests "-sf=*keeper_test.cpp" --first=44 --last=51)
add_test(NAME keeper_7 COMMAND core_tests "-sf=*keeper_test.cpp" --first=52)
list(JOIN PART_FILES "," files)
add_test(NAME others COMMAND core_tests "-sfe=${files}")
