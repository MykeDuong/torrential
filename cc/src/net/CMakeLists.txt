add_library(net)

target_sources(net
  PRIVATE
    epoll_reactor.cc
    io_context.cc
    unique_fd.cc

  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/src
    FILES
      epoll_reactor.h
      io_context.h
      unique_fd.h
      handler.h
)

target_link_libraries(net PUBLIC result)
target_link_libraries(net PRIVATE result_macros)
target_link_libraries(net PRIVATE result_error)
