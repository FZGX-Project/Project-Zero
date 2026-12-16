# Build step (src/render/gl/CMakeLists.txt): a GLSL file -> a C++ string literal (raw string pieces) to #include.
# cmake -DIN=<shader> -DOUT=<file.inc> [-DINCLUDE_DIRS=<dir;dir>] [-DEXPANDED=<file>] -P embed_glsl.cmake
# With INCLUDE_DIRS, every line `#include "NAME"` of the shader (spaces after it allowed, also on consecutive lines) is
# replaced by the file NAME of the first of those folders that has it (one level: the vendored shader code of
# third_party/fxaa and third_party/smaa; ctest render_gl_embed_includes, check_embed_glsl.cmake), and the line
# `#extension GL_GOOGLE_include_directive : require` (which lets glslc read the Vulkan copies' includes) is dropped:
# OpenGL drivers know neither. Characters outside ASCII in an included file (comments of SMAA.hlsl) become '?', and a
# backslash ending one of its lines gets a space after it.
# EXPANDED: the shader as embedded is also written there (glslangValidator checks those files).
file(READ "${IN}" text)
string(REPLACE "\r\n" "\n" text "${text}")
if(text MATCHES "[^\n\t -~]")
  message(FATAL_ERROR "${IN}: only ASCII characters please (the shader is embedded as a string literal)")
endif()
if(INCLUDE_DIRS)
  string(REPLACE "#extension GL_GOOGLE_include_directive : require\n" "" text "${text}")
  # Line by line through the shader's own text (the included files are not searched again): a match takes its line's
  # newline with it, so the text after it starts at that newline again - an #include on the very next line is found
  # too. A newline in front and one at the end make the first and the last line lines like the others.
  set(rest "\n${text}\n")
  set(done "")
  while(rest MATCHES "\n#include \"([^\"\n]+)\"[ \t]*\n")
    set(line "${CMAKE_MATCH_0}")
    set(name "${CMAKE_MATCH_1}")
    string(FIND "${rest}" "${line}" at)  # (the first occurrence: the one the regular expression found)
    string(SUBSTRING "${rest}" 0 ${at} before)
    string(LENGTH "${line}" n)
    math(EXPR next "${at} + ${n} - 1")  # (from the line's newline on)
    string(SUBSTRING "${rest}" ${next} -1 rest)
    set(found "")
    foreach(dir IN LISTS INCLUDE_DIRS)
      if(NOT found AND EXISTS "${dir}/${name}")
        set(found "${dir}/${name}")
      endif()
    endforeach()
    if(NOT found)
      message(FATAL_ERROR "${IN}: #include \"${name}\" not found in ${INCLUDE_DIRS}")
    endif()
    file(READ "${found}" inc)
    string(REPLACE "\r\n" "\n" inc "${inc}")
    string(REGEX REPLACE "[^\n\t -~]" "?" inc "${inc}")
    # a backslash at the end of a line (SMAA.hlsl's ASCII-art title) would be a line continuation, which GLSL before
    # 4.20 does not have: a space after it
    string(REGEX REPLACE "\\\\\n" "\\\\ \n" inc "${inc}")
    string(APPEND done "${before}\n// ---- ${name} (embedded) ----\n${inc}\n// ---- end of ${name} ----")
  endwhile()
  string(APPEND done "${rest}")
  string(LENGTH "${done}" n)
  math(EXPR n "${n} - 2")
  string(SUBSTRING "${done}" 1 ${n} text)  # (without the two newlines added in front and at the end)
endif()
if(EXPANDED)
  file(WRITE "${EXPANDED}.tmp" "${text}")
  file(COPY_FILE "${EXPANDED}.tmp" "${EXPANDED}" ONLY_IF_DIFFERENT)
  file(REMOVE "${EXPANDED}.tmp")
endif()
# pieces of at most 8000 characters: some compilers limit the length of one literal; adjacent ones are concatenated
string(LENGTH "${text}" len)
set(out "")
set(pos 0)
while(pos LESS len)
  string(SUBSTRING "${text}" ${pos} 8000 piece)
  string(APPEND out "R\"fzgx_glsl(${piece})fzgx_glsl\"\n")
  math(EXPR pos "${pos} + 8000")
endwhile()
file(WRITE "${OUT}.tmp" "${out}")
file(COPY_FILE "${OUT}.tmp" "${OUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}.tmp")
