cmake_minimum_required(VERSION 3.28)

project(librss
    VERSION 0.1.0
    DESCRIPTION "Zero-dependency Modern C++26 RSS/Atom/RDF parser and serializer"
    LANGUAGES CXX
)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(LIBRSS_BUILD_TESTS "Build librss unit and integration tests" ON)
option(LIBRSS_BUILD_EXAMPLES "Build librss example executables" ON)
option(LIBRSS_BUILD_MODULE "Build optional C++20/26 module interface (export module librss)" OFF)
option(LIBRSS_ENABLE_WERROR "Treat compiler warnings as errors for librss targets" ON)
option(LIBRSS_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

# Internal warning interface (never leaked to downstream consumers)
add_library(librss_warnings INTERFACE)
target_compile_options(librss_warnings INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wconversion
    -Wsign-conversion
    -Wshadow
    -Wnon-virtual-dtor
    -Wold-style-cast
    -Woverloaded-virtual
    -Wnull-dereference
    -Wformat=2
    $<$<BOOL:${LIBRSS_ENABLE_WERROR}>:-Werror>
)

if(LIBRSS_ENABLE_SANITIZERS)
    target_compile_options(librss_warnings INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(librss_warnings INTERFACE -fsanitize=address,undefined)
endif()

add_library(librss
    src/error.cpp
    src/feed.cpp
    src/url.cpp
    src/crypto/sha256.cpp
    src/date/datetime.cpp
    src/xml/encoding.cpp
    src/xml/entities.cpp
    src/xml/tokenizer.cpp
    src/xml/dom.cpp
    src/format/extensions.cpp
    src/format/rss2.cpp
    src/format/atom1.cpp
    src/format/rdf1.cpp
    src/parser.cpp
    src/serializer.cpp
    src/discovery.cpp
    src/bot_utils.cpp
)
add_library(librss::librss ALIAS librss)

target_compile_features(librss PUBLIC cxx_std_26)
set_target_properties(librss PROPERTIES
    CXX_STANDARD 26
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
)

target_include_directories(librss
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(librss PRIVATE $<BUILD_INTERFACE:librss_warnings>)

if(LIBRSS_BUILD_MODULE)
    add_library(librss_module STATIC)
    add_library(librss::module ALIAS librss_module)
    target_sources(librss_module
        PUBLIC
            FILE_SET CXX_MODULES
            BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/modules
            FILES ${CMAKE_CURRENT_SOURCE_DIR}/modules/librss.cppm
    )
    target_compile_features(librss_module PUBLIC cxx_std_26)
    set_target_properties(librss_module PROPERTIES
        CXX_STANDARD 26
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(librss_module PUBLIC librss PRIVATE librss_warnings)
endif()

if(LIBRSS_BUILD_EXAMPLES)
    add_executable(rss_inspect examples/rss_inspect.cpp)
    target_link_libraries(rss_inspect PRIVATE librss::librss librss_warnings)
    set_target_properties(rss_inspect PROPERTIES
        CXX_STANDARD 26
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
endif()

if(LIBRSS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# Install & CMake package config
install(TARGETS librss
    EXPORT librssTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY include/librss DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/librssConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/librssConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/librss
)

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/librssConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(EXPORT librssTargets
    FILE librssTargets.cmake
    NAMESPACE librss::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/librss
)

install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/librssConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/librssConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/librss
)
