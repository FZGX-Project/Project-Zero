# ctest app_window_subsystem (tests/cmake/v090_window.cmake): ProjectZero.exe must be a window program, so that no
# text window opens with it: the Subsystem field of its PE header is 2 (IMAGE_SUBSYSTEM_WINDOWS_GUI; 3 = a console
# program). The other programs of the build (fzgx-extract, the tools, the test programs) stay console programs.
#   cmake -DEXE=<ProjectZero.exe> -P check_subsystem.cmake
file(READ "${EXE}" lfanew_hex OFFSET 60 LIMIT 4 HEX)  # e_lfanew: where the PE header starts (little endian)
string(SUBSTRING "${lfanew_hex}" 0 2 byte0)
string(SUBSTRING "${lfanew_hex}" 2 2 byte1)
string(SUBSTRING "${lfanew_hex}" 4 2 byte2)
string(SUBSTRING "${lfanew_hex}" 6 2 byte3)
math(EXPR lfanew "0x${byte3}${byte2}${byte1}${byte0}")
file(READ "${EXE}" pe_signature OFFSET ${lfanew} LIMIT 4 HEX)
if(NOT pe_signature STREQUAL "50450000")
  message(FATAL_ERROR "${EXE}: no PE signature at offset ${lfanew} (${pe_signature})")
endif()
# the optional header follows the 4-byte signature and the 20-byte file header; Subsystem is at its offset 68 (the
# same in PE32 and PE32+)
math(EXPR subsystem_at "${lfanew} + 24 + 68")
file(READ "${EXE}" subsystem_hex OFFSET ${subsystem_at} LIMIT 2 HEX)
if(NOT subsystem_hex STREQUAL "0200")
  message(FATAL_ERROR "${EXE}: subsystem bytes ${subsystem_hex}, expected 0200 (a window program; 0300 = a console "
                      "program: a text window opens with it)")
endif()
message("${EXE}: a window program (subsystem 2)")
