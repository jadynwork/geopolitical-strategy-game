add_executable(gsg_headless
  main.cpp
)

target_link_libraries(gsg_headless PRIVATE gsg::sim gsg::data)

target_compile_features(gsg_headless PRIVATE cxx_std_20)

# Default real-country roster (compile-time path into the source tree).
# data/world/example remains available via --world.
if(NOT GSG_DATA_ROOT)
  message(FATAL_ERROR "GSG_DATA_ROOT was not set by src/data; cannot default --world.")
endif()
target_compile_definitions(gsg_headless PRIVATE
  "GSG_DEFAULT_WORLD_DIR=\"${GSG_DATA_ROOT}/world/roster\""
)

if(MSVC)
  target_compile_options(gsg_headless PRIVATE /W4 /permissive- /Zc:__cplusplus)
else()
  target_compile_options(gsg_headless PRIVATE -Wall -Wextra -Wpedantic)
endif()
