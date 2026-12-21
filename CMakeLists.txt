cmake_minimum_required(VERSION 3.16)
project(procmon C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Строгие предупреждения компилятора
add_compile_options(-Wall -Wextra -pedantic)

# Опция для проверки утечек памяти (AddressSanitizer)
option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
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
