# pad: controllers (PAD), serial-interface queries (SI) on SDL3 gamepads (read by the input thread) + keyboard
target_sources(fzgx_port PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/host_gamepads.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/pad.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/pad_mapping.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/pad_settings.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/si.cpp)
