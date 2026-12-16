# card: memory cards as folders of .gci files; storage helpers shared with pad
target_sources(fzgx_port PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/backup.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/card.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/notice.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/storage.cpp)
