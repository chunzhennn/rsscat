add_executable(rsscat_tests
  test_net_crypto.cpp
  test_config.cpp
  test_db.cpp
  test_http_auth.cpp
  test_dsl_llm_article.cpp
  test_e2e.cpp
)

target_link_libraries(rsscat_tests
  PRIVATE
    rsscat_core
    rsscat_warnings
    GTest::gtest_main
)

gtest_discover_tests(rsscat_tests)
