# ctest render_gl_embed_includes: embed_glsl.cmake replaces every `#include "NAME"` line of a shader - on the first
# line, on consecutive lines (the second of two used to stay a raw #include: the match of the first took the newline
# the second needed), with spaces after it and on the last line without a newline - and nothing else.
#   cmake -DEMBED=<embed_glsl.cmake> -DOUT=<fresh folder> -P check_embed_glsl.cmake
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/inc")
# (semicolons in the text: CMake lists must not cut it)
file(WRITE "${OUT}/inc/a.glsl" "float a() { return 1.0; }")
file(WRITE "${OUT}/inc/b.glsl" "float b() { return 2.0; }")
file(WRITE "${OUT}/test.glsl"
     "#include \"a.glsl\"\n#include \"b.glsl\"\nvoid main() {}\n#include \"a.glsl\"  \n#include \"b.glsl\"")
execute_process(COMMAND "${CMAKE_COMMAND}" -DIN=${OUT}/test.glsl -DOUT=${OUT}/test.inc -DINCLUDE_DIRS=${OUT}/inc
                        -DEXPANDED=${OUT}/expanded.glsl -P "${EMBED}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "embed_glsl.cmake failed (exit ${rc}):\n${out}${err}")
endif()
file(READ "${OUT}/expanded.glsl" got)
set(a "// ---- a.glsl (embedded) ----\nfloat a() { return 1.0; }\n// ---- end of a.glsl ----")
set(b "// ---- b.glsl (embedded) ----\nfloat b() { return 2.0; }\n// ---- end of b.glsl ----")
set(want "${a}\n${b}\nvoid main() {}\n${a}\n${b}")
if(NOT got STREQUAL want)
  message(FATAL_ERROR "the expanded shader is not as expected:\n---- got:\n${got}\n---- expected:\n${want}")
endif()
message("every #include line expanded (4 of 4)")
