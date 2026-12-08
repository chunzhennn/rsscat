find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(librss_tests
    test_url.cpp
    test_datetime.cpp
    test_xml.cpp
    test_rss2.cpp
    test_atom1.cpp
    test_rdf1.cpp
    test_serializer.cpp
    test_discovery.cpp
    test_bot_utils.cpp
    test_security.cpp
)

target_link_libraries(librss_tests
    PRIVATE
        librss::librss
        librss_warnings
        GTest::gtest_main
)

target_compile_definitions(librss_tests
    PRIVATE
        LIBRSS_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

set_target_properties(librss_tests PROPERTIES
    CXX_STANDARD 26
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

gtest_discover_tests(librss_tests)

if(LIBRSS_BUILD_MODULE)
    add_executable(librss_module_test test_module.cpp)
    target_link_libraries(librss_module_test
        PRIVATE
            librss::module
            librss_warnings
    )
    set_target_properties(librss_module_test PROPERTIES
        CXX_STANDARD 26
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME librss_module_smoke COMMAND librss_module_test)
endif()
