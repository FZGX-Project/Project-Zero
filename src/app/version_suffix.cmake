# The version text of a release candidate (src/app/CMakeLists.txt, tests/app/check_version_suffix.cmake):
#   fzgx_version_text(<project version> <suffix> <out variable>)
# sets <out variable> to "<project version><suffix>" (e.g. "1.0.0-rc1") and stops the configure step with an error
# unless the suffix is empty (a release) or "-rc<N>" with N = 1, 2, ... (a release candidate).
function(fzgx_version_text project_version suffix out)
  if(NOT "${suffix}" STREQUAL "" AND NOT "${suffix}" MATCHES "^-rc[1-9][0-9]*$")
    message(FATAL_ERROR "FZGX_VERSION_SUFFIX is \"${suffix}\": it must be empty (a release) or -rc<N> (a release "
                        "candidate: -rc1, -rc2, ...)")
  endif()
  set(${out} "${project_version}${suffix}" PARENT_SCOPE)
endfunction()
