add_executable(gsg_headless
  main.cpp
  proof.cpp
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

# Inertia proof scenarios (docs/INERTIA_ARCHITECTURE.md section 6). Each runs
# four in-game years several times, so they carry the "proof" label and CI
# runs them in their own step (ctest -L proof), apart from the quick tests.
# The same commit's divergence proof has taken 10 to 30+ minutes on hosted
# runners (the unit tests 90 s to 230 s), so the limit is an hour: it only
# catches a hang, not a slow machine.
if(BUILD_TESTING)
  foreach(scenario tanker divergence small lockin)
    add_test(NAME proof_${scenario} COMMAND gsg_headless --proof ${scenario} --seed 1)
    set_tests_properties(proof_${scenario} PROPERTIES LABELS proof TIMEOUT 3600)
  endforeach()
endif()
