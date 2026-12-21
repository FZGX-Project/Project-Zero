add_executable(fzgx main.cpp console.cpp input_script.cpp profiler.cpp save_check.c save_notices.cpp save_import.c
                    save_import_walk.cpp dev_commands.c dev_pilot.c dev_memory.c mem_log.cpp
                    diag.cpp diag_game.c diag_util.cpp problem_report.cpp session_log.cpp parity.cpp parity_game.c
                    wide_screen_game.c dol_assets.cpp dol_assets_game.c disc_texts.cpp disc_texts_game.c
                    crash.cpp crash_util.cpp stall.cpp stall_stack.cpp cpu_check.cpp settings.cpp frame_pacer.cpp
                    ui/ui.cpp ui/settings_ui.cpp ui/controls_page.cpp ui/launcher.cpp ui/game_menu.cpp ui/fps_counter.cpp)
target_link_libraries(fzgx PRIVATE fzgx_game fzgx_port fzgx_render fzgx_extract fzgx_imgui SDL3::SDL3)
# The program file is ProjectZero(.exe) (the project's name since 0.1.9, docs/STATUS.md); the target keeps its name fzgx
# so that $<TARGET_FILE:fzgx> and the other references in the build and the tests stay as they are.
set_target_properties(fzgx PROPERTIES OUTPUT_NAME ProjectZero)
# The version text: the project's version and FZGX_VERSION_SUFFIX (empty by default: a release; -rc<N> for a release
# candidate, `-DFZGX_VERSION_SUFFIX=-rc1`, never committed). The program then names itself "1.0.0-rc1 <commit> <date>"
# and its version information's text is 1.0.0-rc1; the version information's numbers stay 1,0,0,0. Anything else is
# refused here (src/app/version_suffix.cmake).
set(FZGX_VERSION_SUFFIX "" CACHE STRING "Version suffix of a release candidate (-rc1, -rc2, ...); empty: a release")
include(${CMAKE_CURRENT_SOURCE_DIR}/version_suffix.cmake)
fzgx_version_text("${PROJECT_VERSION}" "${FZGX_VERSION_SUFFIX}" fzgx_version_text_value)
# (a cache entry: the tests read it too)
set(FZGX_VERSION_TEXT "${fzgx_version_text_value}" CACHE INTERNAL "The version text (src/app/CMakeLists.txt)")
if(WIN32)
  # the program's icon (tools/package/make_icon.ps1 makes ProjectZero.ico from the project's artwork), its version
  # information (Properties > Details) from the project's version (version_resource.h in the build folder) and its
  # application manifest (ProjectZero.manifest: Common Controls 6, for the message boxes)
  configure_file(version_resource.h.in ${CMAKE_CURRENT_BINARY_DIR}/version_resource.h @ONLY)
  target_sources(fzgx PRIVATE ProjectZero.rc)
  # (the resource compiler writes no dependency file: the files the .rc reads are listed, so a change rebuilds it)
  set(fzgx_rc_inputs ${CMAKE_CURRENT_BINARY_DIR}/version_resource.h ${CMAKE_CURRENT_SOURCE_DIR}/ProjectZero.ico
                     ${CMAKE_CURRENT_SOURCE_DIR}/ProjectZero.manifest)
  set_source_files_properties(ProjectZero.rc PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_BINARY_DIR}
                                                        OBJECT_DEPENDS "${fzgx_rc_inputs}")
  # a window program (-mwindows): no text window opens with it, also not for a moment. Started from Explorer or a
  # shortcut it has no standard handles; console.h gives its output a place (the session log), and --console shows it
  # in a text window. The entry point stays SDL's WinMain (SDL_main.h), as for the console program before.
  set_target_properties(fzgx PROPERTIES WIN32_EXECUTABLE ON)
  # crash reports (crash.h): MiniDumpWriteDump, symbol names from PDB files / exports
  target_link_libraries(fzgx PRIVATE dbghelp)
else()
  # crash reports name the functions of the stack with dladdr, which sees exported symbols only
  set_target_properties(fzgx PROPERTIES ENABLE_EXPORTS ON)
  target_link_libraries(fzgx PRIVATE ${CMAKE_DL_LIBS})
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # The Linux play folder (tools/package/make_play_folder_linux.sh): the program finds SDL 3 in lib/ next to itself
  # (run path $ORIGIN/lib, no folder of the build machine), and the build puts SDL's library there too, so the program
  # starts the same way from the build folder and from a play folder.
  set_target_properties(fzgx PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN/lib")
  add_custom_command(TARGET fzgx POST_BUILD
                     COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:fzgx>/lib
                     COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3>
                             $<TARGET_FILE_DIR:fzgx>/lib/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3>
                     VERBATIM)
endif()

if(APPLE)
  # The program finds SDL 3 and MoltenVK in lib/ next to itself (the build folder: copied there by the build, so that
  # its run path names no folder of the build machine) or in the Frameworks folder of ProjectZero.app
  # (tools/package/make_app_macos.sh).
  set_target_properties(fzgx PROPERTIES BUILD_WITH_INSTALL_RPATH ON
                                        INSTALL_RPATH "@executable_path/lib;@executable_path/../Frameworks")
  add_custom_command(TARGET fzgx POST_BUILD
                     COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:fzgx>/lib
                     COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3>
                             $<TARGET_FILE_DIR:fzgx>/lib/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3>
                     COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FZGX_MOLTENVK}
                             $<TARGET_FILE_DIR:fzgx>/lib/libMoltenVK.dylib
                     VERBATIM)
  target_link_libraries(fzgx PRIVATE "-framework CoreFoundation")  # crash.cpp's error box
endif()

# The program version (version.h, docs/DIAGNOSTICS.md): version.cmake writes version.c at every build from git (the
# commit, uncommitted changes) and the date; the file only changes (and the program only relinks) when the text does.
# FZGX_VERSION_PIN (empty by default; never set for a release): a proof build's fixed version text (version.cmake).
set(FZGX_VERSION_PIN "" CACHE STRING "Fixed version text of a proof build (tools/test/same_code.py); empty: from git")
set(FZGX_VERSION_C ${CMAKE_CURRENT_BINARY_DIR}/version.c)
add_custom_target(fzgx_version
                  COMMAND ${CMAKE_COMMAND} -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${FZGX_VERSION_C}
                          -DPROJECT_VERSION=${PROJECT_VERSION} -DFZGX_VERSION_TEXT=${FZGX_VERSION_TEXT}
                          -DFZGX_VERSION_PIN=${FZGX_VERSION_PIN}
                          -P ${CMAKE_CURRENT_SOURCE_DIR}/version.cmake
                  BYPRODUCTS ${FZGX_VERSION_C}
                  VERBATIM)
target_sources(fzgx PRIVATE ${FZGX_VERSION_C})
target_include_directories(fzgx PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_dependencies(fzgx fzgx_version)
