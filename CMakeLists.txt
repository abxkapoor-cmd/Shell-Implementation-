cmake_minimum_required(VERSION 3.16)
project(s3 VERSION 1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# prefer GNU readline when homebrew also has the macOS compatibility headers
find_path(READLINE_INCLUDE_DIR readline/readline.h
    HINTS /opt/homebrew/opt/readline/include /usr/local/opt/readline/include)
find_library(READLINE_LIBRARY NAMES readline
    HINTS /opt/homebrew/opt/readline/lib /usr/local/opt/readline/lib)
if(NOT READLINE_INCLUDE_DIR OR NOT READLINE_LIBRARY)
    message(FATAL_ERROR "GNU Readline is required. Install readline on macOS or libreadline-dev on Ubuntu.")
endif()

add_executable(s3 s3main.c s3.c parser.c jobs.c input.c)
target_include_directories(s3 PRIVATE "${READLINE_INCLUDE_DIR}")
target_link_libraries(s3 PRIVATE "${READLINE_LIBRARY}")
target_compile_options(s3 PRIVATE -Wall -Wextra -Wpedantic)
