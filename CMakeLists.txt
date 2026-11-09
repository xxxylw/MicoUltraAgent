cmake_minimum_required(VERSION 3.20)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" MICO_RELEASE_VERSION LIMIT_COUNT 1)
if(NOT MICO_RELEASE_VERSION MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)(-[a-zA-Z0-9.]+)?$")
  message(FATAL_ERROR "Invalid VERSION")
endif()
project(MICOUltraAgent VERSION ${CMAKE_MATCH_1} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
option(MICO_WITH_RDK "Build native RDK 2.1 program adapter" OFF)
option(MICO_WITH_AMR "Build native AMR SDK station adapter" OFF)
add_subdirectory(vendor)

add_library(micoultra_core
  src/agent_runtime.cpp
  src/aiui_client.cpp
  src/aiui_event_logger.cpp
  src/display_client.cpp
  src/config.cpp
  src/conversation_context.cpp
  src/io_context_runner.cpp
  src/model_client.cpp
  src/robot_adapters.cpp
  src/robot_executor.cpp
  src/runtime.cpp
  src/knowledge_base.cpp
  src/weather.cpp
  src/tools.cpp
  src/aiui/channel.cpp
  src/aiui/protocol.cpp
  src/web/stdio_bridge.cpp
)
target_include_directories(micoultra_core PUBLIC include PRIVATE internal)
target_link_libraries(micoultra_core PUBLIC Boost::headers nlohmann_json::nlohmann_json
  spdlog::spdlog_header_only fmt::fmt-header-only Threads::Threads PRIVATE ZLIB::ZLIB OpenSSL::SSL OpenSSL::Crypto)
target_compile_options(micoultra_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
target_compile_definitions(micoultra_core PRIVATE MICO_VERSION="${MICO_RELEASE_VERSION}")
if(MICO_WITH_RDK)
  target_link_libraries(micoultra_core PRIVATE flexiv::flexiv_rdk)
  target_compile_definitions(micoultra_core PRIVATE MICO_WITH_RDK)
endif()
if(MICO_WITH_AMR)
  target_link_libraries(micoultra_core PRIVATE flexiv::flexiv_amr)
  target_compile_definitions(micoultra_core PRIVATE MICO_WITH_AMR)
endif()
add_executable(micoultra-agent src/main.cpp)
target_link_libraries(micoultra-agent PRIVATE micoultra_core)
target_compile_options(micoultra-agent PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
mico_vendor_runtime_path(micoultra-agent)

install(TARGETS micoultra-agent RUNTIME DESTINATION bin)
install(FILES config/example.json DESTINATION config)
install(DIRECTORY knowledge/ DESTINATION knowledge)
install(DIRECTORY vendor/licenses/ DESTINATION share/micoultra/vendor/licenses)
install(FILES vendor/manifest.json vendor/SHA256SUMS vendor/README.md DESTINATION share/micoultra/vendor)
foreach(package boost json fmt spdlog openssl zlib asio eigen rdk amr)
  install(FILES "vendor/${package}/LICENSE" "vendor/${package}/VERSION"
    DESTINATION "share/micoultra/vendor/${package}")
endforeach()
if(MICO_WITH_RDK)
  install(DIRECTORY vendor/rdk/lib/${MICO_VENDOR_PLATFORM}/runtime/ DESTINATION lib)
  install(DIRECTORY vendor/rdk/licenses/ DESTINATION share/micoultra/vendor/rdk/licenses)
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
