add_library(fzgx_extract STATIC
  avlz.cpp
  disc.cpp
  dol.cpp
  extract.cpp
  program.cpp
  rel.cpp
  sha1.cpp
  text_windows.cpp
)
target_include_directories(fzgx_extract PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(fzgx_extract PUBLIC cxx_std_20)

add_executable(fzgx-extract main.cpp)
target_link_libraries(fzgx-extract PRIVATE fzgx_extract)
