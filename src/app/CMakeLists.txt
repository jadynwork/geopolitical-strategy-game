add_executable(gsg_headless
  main.cpp
)

target_link_libraries(gsg_headless PRIVATE gsg::sim)

target_compile_features(gsg_headless PRIVATE cxx_std_20)

if(MSVC)
  target_compile_options(gsg_headless PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_headless PRIVATE -Wall -Wextra -Wpedantic)
endif()
