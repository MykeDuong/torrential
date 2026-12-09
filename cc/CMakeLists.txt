cmake_minimum_required(VERSION 4.3)

project(Torrential LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(
    -fno-exceptions
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # DEBUG (semicolons split flags into separate compiler arguments)
    add_compile_options(
        "$<$<CONFIG:Debug>:-O0;-g3;-fno-omit-frame-pointer;-fsanitize=address,undefined>"
    )
    add_link_options(
        "$<$<CONFIG:Debug>:-fsanitize=address,undefined>"
    )

    # RELEASE (PROD)
    add_compile_options(
        "$<$<CONFIG:Release>:-O3;-fstack-protector-strong;-fPIE>"
    )
    add_compile_definitions(
        "$<$<CONFIG:Release>:_FORTIFY_SOURCE=2>"
    )
    add_link_options(
        "$<$<CONFIG:Release>:-pie;-Wl,-z,relro,-z,now>"
    )
endif()

include(FetchContent)
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG        v1.18.0
  GIT_SHALLOW    TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_compile_options(
    -Wall
    -Wextra
    -Werror
    -Wpedantic
)

enable_testing()

add_subdirectory(src)
add_subdirectory(test)
