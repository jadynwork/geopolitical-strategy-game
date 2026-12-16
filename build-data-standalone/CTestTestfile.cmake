# CMake generated Testfile for 
# Source directory: /workspace/src/data
# Build directory: /workspace/build-data-standalone
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test([=[gsg_data_loader]=] "/workspace/build-data-standalone/gsg_data_tests")
set_tests_properties([=[gsg_data_loader]=] PROPERTIES  ENVIRONMENT "GSG_DATA_ROOT=/workspace/data" _BACKTRACE_TRIPLES "/workspace/src/data/CMakeLists.txt;56;add_test;/workspace/src/data/CMakeLists.txt;0;")
