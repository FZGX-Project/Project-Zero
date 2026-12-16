# ctest app_version_suffix (tests/cmake/v100_version.cmake): the release candidate's version suffix without building a
# program (src/app/version_suffix.cmake, src/app/version.cmake):
#   cmake -DSRC=<repository> -DOUT=<scratch folder> -P check_version_suffix.cmake
# - fzgx_version_text gives "0.0.1-rc1" for the suffix -rc1 and "0.0.1" for none;
# - a suffix other than -rc<N> (-beta, rc1, -rc, -rc0, -RC1, "-rc1 x") stops the configure step with an error (each in
#   a cmake process of its own, MODE=refuse);
# - version.cmake writes "0.0.1-rc1 <commit> <date>" for the text 0.0.1-rc1, "0.0.1 <commit> <date>" without a text
#   (as before the suffix), and the pinned text alone when FZGX_VERSION_PIN is set.
if(MODE STREQUAL "refuse")
  include("${SRC}/src/app/version_suffix.cmake")
  fzgx_version_text(0.0.1 "${SUFFIX}" text)
  message("accepted: ${text}")
  return()
endif()
foreach(v SRC OUT)
  if(NOT ${v})
    message(FATAL_ERROR "check_version_suffix: -D${v}=... is missing")
  endif()
endforeach()
include("${SRC}/src/app/version_suffix.cmake")
fzgx_version_text(0.0.1 "-rc1" text)
if(NOT text STREQUAL "0.0.1-rc1")
  message(FATAL_ERROR "check_version_suffix: the suffix -rc1 gave \"${text}\", not 0.0.1-rc1")
endif()
fzgx_version_text(0.0.1 "" text)
if(NOT text STREQUAL "0.0.1")
  message(FATAL_ERROR "check_version_suffix: no suffix gave \"${text}\", not 0.0.1")
endif()
foreach(bad "-beta" "rc1" "-rc" "-rc0" "-RC1" "-rc1 x")
  execute_process(COMMAND "${CMAKE_COMMAND}" -DMODE=refuse "-DSUFFIX=${bad}" -DSRC=${SRC}
                          -P "${CMAKE_CURRENT_LIST_FILE}"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(rc EQUAL 0 OR NOT err MATCHES "FZGX_VERSION_SUFFIX is")
    message(FATAL_ERROR "check_version_suffix: the suffix \"${bad}\" was not refused (exit ${rc}):\n${out}${err}")
  endif()
endforeach()

# version.cmake: the text with the suffix, the text before the suffix existed, the pinned text
file(MAKE_DIRECTORY "${OUT}")
function(version_text what out_text)
  set(file "${OUT}/version_${what}.c")
  execute_process(COMMAND "${CMAKE_COMMAND}" -DSRC=${SRC} -DOUT=${file} -DPROJECT_VERSION=0.0.1 ${ARGN}
                          -P "${SRC}/src/app/version.cmake"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "check_version_suffix: version.cmake (${what}) failed (${rc}):\n${out}${err}")
  endif()
  file(READ "${file}" body)
  string(REGEX MATCH "const char fzgx_version\\[\\] = \"([^\"]*)\"" line "${body}")
  set(${out_text} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()
version_text(rc1 text -DFZGX_VERSION_TEXT=0.0.1-rc1)
if(NOT text MATCHES "^0\\.0\\.1-rc1 [^ ]+ [0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$")
  message(FATAL_ERROR "check_version_suffix: version.cmake with the text 0.0.1-rc1 wrote \"${text}\"")
endif()
version_text(plain text)
if(NOT text MATCHES "^0\\.0\\.1 [^ ]+ [0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$")
  message(FATAL_ERROR "check_version_suffix: version.cmake without a text wrote \"${text}\"")
endif()
version_text(pin text -DFZGX_VERSION_TEXT=0.0.1-rc1 -DFZGX_VERSION_PIN=proof)
if(NOT text STREQUAL "proof")
  message(FATAL_ERROR "check_version_suffix: version.cmake with FZGX_VERSION_PIN=proof wrote \"${text}\"")
endif()
message("check_version_suffix: ok")
