# gx: GX API front end (state tracking, vertex assembly, display lists, texture cache)
target_sources(fzgx_render PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/gx_state.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gx_texture.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gx_vertex.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/interp.cpp)
