# Native implementation of the SDK / middleware APIs the game uses (see include/dolphin, include/cri).
add_library(fzgx_port STATIC)
target_include_directories(fzgx_port PUBLIC ${PROJECT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(fzgx_port PUBLIC SDL3::SDL3 fzgx_extract fzgx_render)

# Each area owns its own CMakeLists.txt and adds sources with target_sources(fzgx_port ...).
add_subdirectory(os)
add_subdirectory(dvd)
add_subdirectory(vi)
add_subdirectory(pad)
add_subdirectory(card)
add_subdirectory(audio)
add_subdirectory(cri)
add_subdirectory(mtx)
add_subdirectory(jpeg)
