add_executable(io_context_tests)

target_sources(io_context_tests PRIVATE io_context_tests.cc)

target_link_libraries(io_context_tests PRIVATE
  net
  GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(io_context_tests)
