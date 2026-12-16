add_subdirectory(result)
add_subdirectory(net)
add_executable(torrential)

target_sources(torrential
  PRIVATE
    main.cc
)

target_link_libraries(torrential PRIVATE net)
