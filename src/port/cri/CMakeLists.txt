# cri: ADX / AHX decoders, the native ADXT stream player and the native Sofdec movie player
target_sources(fzgx_port PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/cri_codec.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/adxt.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/mwsfd.cpp)

# pl_mpeg (third_party/pl_mpeg, MIT): the MPEG-1 video decoder of the Sofdec player
add_library(fzgx_pl_mpeg STATIC ${PROJECT_SOURCE_DIR}/third_party/pl_mpeg/pl_mpeg.c)
target_include_directories(fzgx_pl_mpeg PUBLIC ${PROJECT_SOURCE_DIR}/third_party/pl_mpeg)
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(fzgx_pl_mpeg PRIVATE -w)
elseif(MSVC)
  target_compile_options(fzgx_pl_mpeg PRIVATE /w)
endif()
target_link_libraries(fzgx_port PRIVATE fzgx_pl_mpeg)
