add_executable(epoll_reactor_tests)
add_executable(io_context_tests)
add_executable(result_macros_tests)
add_executable(unique_fd_tests)

target_sources(epoll_reactor_tests PRIVATE epoll_reactor_tests.cc)
target_link_libraries(epoll_reactor_tests PRIVATE
  net
  GTest::gtest_main
)


target_sources(io_context_tests PRIVATE io_context_tests.cc)
target_link_libraries(io_context_tests PRIVATE
  net
  GTest::gtest_main
)

target_sources(result_macros_tests PRIVATE result_macros_tests.cc)
target_link_libraries(result_macros_tests PRIVATE
  result_macros
  GTest::gtest_main
)

target_sources(unique_fd_tests PRIVATE unique_fd_tests.cc)
target_link_libraries(unique_fd_tests PRIVATE
  net
  GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(epoll_reactor_tests)
gtest_discover_tests(io_context_tests)
gtest_discover_tests(result_macros_tests)
gtest_discover_tests(unique_fd_tests)
