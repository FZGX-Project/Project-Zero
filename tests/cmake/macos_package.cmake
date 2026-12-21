# macOS: the app (tools/package/make_app_macos.sh; the Linux folder's test is linux_package.cmake).
# Included by tests/CMakeLists.txt after v100_texts.cmake, so its quick test is appended to fzgx_quick_tests here.
#   package_macos_app (quick, a few seconds): a release's folder holds exactly its files and licences, its app has
#     its own SDL 3 and MoltenVK, names no folder of the build machine and is signed, and the app from the release's
#     .zip starts in another folder (tests/package/check_app_macos.cmake).
if(APPLE AND TARGET fzgx)
  find_program(FZGX_MACOS_BASH bash REQUIRED)
  add_test(NAME package_macos_app
           COMMAND ${CMAKE_COMMAND} -DBASH=${FZGX_MACOS_BASH} -DSOURCE=${PROJECT_SOURCE_DIR}
                   -DBUILD=${PROJECT_BINARY_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/package_macos_app
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/package/check_app_macos.cmake)
  set_tests_properties(package_macos_app PROPERTIES TIMEOUT 300)
  list(APPEND fzgx_quick_tests package_macos_app)
endif()
