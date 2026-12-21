cmake_minimum_required(VERSION 3.16)
project(procmon C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_compile_options(-Wall -Wextra -Wpedantic)

option(ENABLE_ASAN "Включить санитайзеры памяти для отладки" OFF)
if(ENABLE_ASAN)
    add_compile_options(-fsanitize=address,undefined -g)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(Curses REQUIRED)
include_directories(include ${CURSES_INCLUDE_DIR})

add_executable(procmon
    src/main.c
    src/collector.c
    src/controller.c
    src/ui.c
)
target_link_libraries(procmon ${CURSES_LIBRARIES})

# Интеграция тестов в CTest
enable_testing()
add_executable(unit_tests
    tests/test_controller.c
    src/collector.c
    src/controller.c
)
add_test(NAME ControllerTests COMMAND unit_tests)
