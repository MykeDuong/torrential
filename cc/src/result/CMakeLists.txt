add_library(result INTERFACE)
add_library(result_macros INTERFACE)
add_library(result_error INTERFACE)

target_sources(result
  INTERFACE
    FILE_SET HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/src
    FILES
      result.h
)

target_sources(result_macros
  INTERFACE
    FILE_SET HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/src
    FILES
      macros.h
)

target_sources(result_error
  INTERFACE
    FILE_SET HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/src
    FILES
      error.h
)
