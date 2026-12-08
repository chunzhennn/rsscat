cmake_minimum_required(VERSION 4.1)

project(rsscat
  VERSION 0.1.0
  DESCRIPTION "Multi-tenant RSS blog monitor and group notification service with OAuth SSO, async DSL, libllm, and webhooks"
  LANGUAGES C CXX
)

option(RSSCAT_BUILD_TESTS "Build rsscat unit and integration tests" ON)
option(RSSCAT_ENABLE_ASAN "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(RSSCAT_ENABLE_WERROR "Treat warnings as errors for rsscat targets" OFF)

set(RSSCAT_LIBLLM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libllm" CACHE PATH "Path to local libllm source directory (falls back to FetchContent if absent)")

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 16)
  message(FATAL_ERROR "rsscat requires GCC 16+ for C++26")
endif()

include(FetchContent)
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(spdlog REQUIRED)
find_package(nlohmann_json QUIET)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PCRE2 REQUIRED IMPORTED_TARGET libpcre2-8)

# Reuse local FetchContent caches if present when caller did not override them.
if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_BOOST AND EXISTS "/home/zqy/workspace/libqqbot/build/_deps/boost-src/CMakeLists.txt")
  set(FETCHCONTENT_SOURCE_DIR_BOOST "/home/zqy/workspace/libqqbot/build/_deps/boost-src" CACHE PATH "" FORCE)
endif()
if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON AND EXISTS "/home/zqy/workspace/libqqbot/build/_deps/nlohmann_json-src/CMakeLists.txt")
  set(FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON "/home/zqy/workspace/libqqbot/build/_deps/nlohmann_json-src" CACHE PATH "" FORCE)
endif()
if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_YYJSON AND EXISTS "${RSSCAT_LIBLLM_DIR}/build/gcc16/_deps/yyjson-src/src/yyjson.c")
  set(FETCHCONTENT_SOURCE_DIR_YYJSON "${RSSCAT_LIBLLM_DIR}/build/gcc16/_deps/yyjson-src" CACHE PATH "" FORCE)
endif()

# Configure subprojects cleanly
set(LIBRSS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LIBRSS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LIBRSS_BUILD_MODULE OFF CACHE BOOL "" FORCE)
set(LIBRSS_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
set(LIBRSS_ENABLE_SANITIZERS ${RSSCAT_ENABLE_ASAN} CACHE BOOL "" FORCE)
add_subdirectory(librss)

set(LLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LLM_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLM_BUILD_E2E OFF CACHE BOOL "" FORCE)
set(LLM_BUILD_ASAN ${RSSCAT_ENABLE_ASAN} CACHE BOOL "" FORCE)
if(EXISTS "${RSSCAT_LIBLLM_DIR}/CMakeLists.txt")
  add_subdirectory("${RSSCAT_LIBLLM_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/libllm_build")
else()
  message(STATUS "Local libllm not found at '${RSSCAT_LIBLLM_DIR}'; fetching from GitHub...")
  FetchContent_Declare(libllm
    URL https://github.com/chunzhennn/libllm/archive/87383c4224c41472681bcd06967f943ccc223f78.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(libllm)
endif()

# SQLite3 amalgamation (self-contained, zero system dev-header dependency)
FetchContent_Declare(sqlite3_amalgamation
  URL https://www.sqlite.org/2025/sqlite-amalgamation-3490100.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(sqlite3_amalgamation)

add_library(rsscat_sqlite3 STATIC
  "${sqlite3_amalgamation_SOURCE_DIR}/sqlite3.c"
)
target_include_directories(rsscat_sqlite3 SYSTEM PUBLIC "${sqlite3_amalgamation_SOURCE_DIR}")
target_compile_definitions(rsscat_sqlite3 PRIVATE
  SQLITE_THREADSAFE=1
  SQLITE_ENABLE_FTS5=1
  SQLITE_ENABLE_JSON1=1
  SQLITE_OMIT_LOAD_EXTENSION=1
  SQLITE_DQS=0
)
target_link_libraries(rsscat_sqlite3 PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
set_target_properties(rsscat_sqlite3 PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(RSSCAT_ENABLE_ASAN)
  target_compile_options(rsscat_sqlite3 PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
endif()

# toml++ (header-only TOML v1.0.0 parser)
FetchContent_Declare(tomlplusplus
  URL https://github.com/marzer/tomlplusplus/archive/refs/tags/v3.4.0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SYSTEM
)
set(TOMLPLUSPLUS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TOMLPLUSPLUS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(tomlplusplus)

# Warnings interface for rsscat targets only
add_library(rsscat_warnings INTERFACE)
target_compile_options(rsscat_warnings INTERFACE
  -Wall
  -Wextra
  -Wpedantic
  -Wconversion
  -Wsign-conversion
  -Wshadow
  -Wnon-virtual-dtor
  -Woverloaded-virtual
  -Wno-missing-field-initializers
  $<$<BOOL:${RSSCAT_ENABLE_WERROR}>:-Werror>
)
if(RSSCAT_ENABLE_ASAN)
  target_compile_options(rsscat_warnings INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(rsscat_warnings INTERFACE -fsanitize=address,undefined)
endif()

set(RSSCAT_CORE_SOURCES
  src/common/crypto.cpp
  src/common/net.cpp
  src/config/config.cpp
  src/db/sqlite_conn.cpp
  src/db/migrations.cpp
  src/db/repository.cpp
  src/db/database.cpp
  src/http/http_client.cpp
  src/http/http_server.cpp
  src/auth/jwt.cpp
  src/auth/oauth_service.cpp
  src/article/article_fetcher.cpp
  src/llm/llm_service.cpp
  src/dsl/parser.cpp
  src/dsl/evaluator.cpp
  src/webhook/webhook_service.cpp
  src/poller/feed_poller.cpp
  src/api/api_handlers.cpp
)

add_library(rsscat_core STATIC ${RSSCAT_CORE_SOURCES})
target_include_directories(rsscat_core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(rsscat_core
  PUBLIC
    librss::librss
    llm::llm
    Boost::asio
    Boost::beast
    nlohmann_json::nlohmann_json
    rsscat_sqlite3
    tomlplusplus::tomlplusplus
    OpenSSL::SSL
    OpenSSL::Crypto
    ZLIB::ZLIB
    spdlog::spdlog
    PkgConfig::PCRE2
    Threads::Threads
  PRIVATE
    rsscat_warnings
)

add_executable(rsscat src/main.cpp)
target_link_libraries(rsscat PRIVATE rsscat_core rsscat_warnings)

if(RSSCAT_BUILD_TESTS)
  enable_testing()
  find_package(GTest REQUIRED)
  include(GoogleTest)
  add_subdirectory(tests)
endif()
