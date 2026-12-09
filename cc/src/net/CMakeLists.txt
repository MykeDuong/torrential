add_library(net)

target_sources(net
  PRIVATE
    io_context.cc

  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/src
    FILES
      io_context.h
)
