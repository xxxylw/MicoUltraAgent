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
find_package(OpenSSL 3.0 REQUIRED)

add_library(micoultra_core
  src/agent_runtime.cpp
  src/aiui_client.cpp
  src/aiui_event_logger.cpp
  src/config.cpp
  src/conversation_context.cpp
  src/io_context_runner.cpp
  src/model_client.cpp
  src/robot_adapters.cpp
  src/robot_executor.cpp
  src/runtime.cpp
  src/tools.cpp
  src/aiui/channel.cpp
  src/aiui/protocol.cpp
  src/web/stdio_bridge.cpp
)
target_include_directories(micoultra_core PUBLIC include PRIVATE internal)
target_link_libraries(micoultra_core PUBLIC Boost::headers nlohmann_json::nlohmann_json
  spdlog::spdlog_header_only fmt::fmt-header-only Threads::Threads PRIVATE ZLIB::ZLIB OpenSSL::SSL OpenSSL::Crypto)
target_compile_options(micoultra_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
option(MICO_WITH_RDK "Build native RDK 2.1 program adapter" OFF)
option(MICO_WITH_AMR "Build native AMR SDK station adapter" OFF)
if(MICO_WITH_RDK)
  set(MICO_RDK_ARCHIVE "" CACHE FILEPATH "Official RDK 2.1 static archive; empty uses installed SDK")
  set(MICO_RDK_INCLUDE_DIR "" CACHE PATH "Matching RDK 2.1 headers")
  set(MICO_RDK_RUNTIME_DIR "" CACHE PATH "Matching RDK shared dependencies")
  if(MICO_RDK_ARCHIVE)
    if(NOT EXISTS "${MICO_RDK_ARCHIVE}" OR NOT EXISTS "${MICO_RDK_INCLUDE_DIR}/flexiv/rdk/robot.hpp")
      message(FATAL_ERROR "RDK archive and matching headers are required")
    endif()
    file(GLOB MICO_RDK_RUNTIME_LIBS "${MICO_RDK_RUNTIME_DIR}/*.so*")
    if(NOT MICO_RDK_RUNTIME_LIBS)
      message(FATAL_ERROR "Matching RDK shared dependencies are required")
    endif()
    target_include_directories(micoultra_core PRIVATE "${MICO_RDK_INCLUDE_DIR}")
    target_link_libraries(micoultra_core PRIVATE "${MICO_RDK_ARCHIVE}" ${MICO_RDK_RUNTIME_LIBS})
  else()
    find_package(flexiv_rdk 2.1 EXACT CONFIG REQUIRED)
    target_link_libraries(micoultra_core PRIVATE flexiv::flexiv_rdk)
  endif()
  target_compile_definitions(micoultra_core PRIVATE MICO_WITH_RDK)
endif()
if(MICO_WITH_AMR)
  find_package(flexiv_amr_sdk 1.0 CONFIG REQUIRED)
  target_link_libraries(micoultra_core PRIVATE flexiv::flexiv_amr)
  target_compile_definitions(micoultra_core PRIVATE MICO_WITH_AMR)
endif()
add_executable(micoultra-agent src/main.cpp)
target_link_libraries(micoultra-agent PRIVATE micoultra_core)
target_compile_options(micoultra-agent PRIVATE -Wall -Wextra -Wpedantic -Wconversion)

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
