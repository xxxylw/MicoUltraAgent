cmake_minimum_required(VERSION 3.20)
project(MICOUltraAgent VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# scripts/bootstrap-deps.sh extracts pinned Jammy packages here, without sudo.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.deps/usr")
  list(PREPEND CMAKE_PREFIX_PATH "${CMAKE_CURRENT_SOURCE_DIR}/.deps/usr")
endif()
find_package(Boost 1.74.0 EXACT CONFIG REQUIRED)
find_package(nlohmann_json 3.10.5 EXACT CONFIG REQUIRED)
find_package(fmt 8.1.1 EXACT CONFIG REQUIRED)
find_package(spdlog 1.9.2 EXACT CONFIG REQUIRED)
find_package(ZLIB 1.2.11 REQUIRED)
find_package(Threads REQUIRED)

add_library(micoultra_core src/config.cpp src/io_context_runner.cpp src/runtime.cpp
  src/aiui_client.cpp src/aiui/channel.cpp src/aiui/protocol.cpp)
target_include_directories(micoultra_core PUBLIC include PRIVATE src)
target_link_libraries(micoultra_core PUBLIC Boost::headers nlohmann_json::nlohmann_json
  spdlog::spdlog_header_only fmt::fmt-header-only Threads::Threads PRIVATE ZLIB::ZLIB)
target_compile_options(micoultra_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
add_executable(micoultra-agent apps/main.cpp)
target_link_libraries(micoultra-agent PRIVATE micoultra_core)
target_compile_options(micoultra-agent PRIVATE -Wall -Wextra -Wpedantic -Wconversion)

include(CTest)
if(BUILD_TESTING)
  add_executable(aiui_protocol_test tests/protocol_test.cpp)
  target_include_directories(aiui_protocol_test PRIVATE src)
  target_link_libraries(aiui_protocol_test PRIVATE micoultra_core ZLIB::ZLIB)
  add_test(NAME aiui_protocol COMMAND aiui_protocol_test)
  set_tests_properties(aiui_protocol PROPERTIES TIMEOUT 10)
  add_executable(io_context_runner_test tests/io_context_runner_test.cpp)
  target_link_libraries(io_context_runner_test PRIVATE micoultra_core)
  add_test(NAME io_context_runner COMMAND io_context_runner_test)
  set_tests_properties(io_context_runner PROPERTIES TIMEOUT 10)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME cli_contract COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.py" "$<TARGET_FILE:micoultra-agent>")
  set_tests_properties(cli_contract PROPERTIES TIMEOUT 20)
  add_test(NAME aiui_integration COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_aiui_integration.py" "$<TARGET_FILE:micoultra-agent>")
  set_tests_properties(aiui_integration PROPERTIES TIMEOUT 40 LABELS "loopback")
endif()
