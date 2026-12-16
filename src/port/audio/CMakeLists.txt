# audio: AX mixer, AXFX, MIX, AXART, AI/AR/ARQ, host output
target_sources(fzgx_port PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/ar.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/ax.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/axart.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/axfx.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/mix.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/output.cpp)
