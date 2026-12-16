# OS: execution model (baton, safe points), time, arena, interrupts, threads, reports.
target_sources(fzgx_port PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/os.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/sched.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/heap_guard.c  # the checking build's heap guard (empty in other builds)
)
