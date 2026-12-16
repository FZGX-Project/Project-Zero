# 0.5.0: every PORT TODO of the program's code is fixed or accepted (docs/STATUS.md 0.5.0).
# Included by tests/CMakeLists.txt after the other 0.5.0 files, so its quick test is appended to fzgx_quick_tests here; the
# labels (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# repo_port_todos (python -I tools/check_port_todos.py, quick, under a second): src/ and include/ hold no "PORT TODO"
# but the ones the script's ALLOWED list names (after 0.5.0 only src/game/main/game.c's efb-readback; empty since 0.6.0
# fixed it), and every listed one is still there. Each line it finds is reported as file:line.

if(Python3_FOUND)
  add_test(NAME repo_port_todos COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check_port_todos.py)
  list(APPEND fzgx_quick_tests repo_port_todos)
endif()
