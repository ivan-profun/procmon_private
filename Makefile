CC = gcc
CFLAGS = -std=c17 -Wall -Wextra -Wpedantic -O2 -Iinclude
LDFLAGS = -lncursesw

# Исходные файлы
SRCS = src/main.c src/collector.c src/controller.c src/ui.c
TEST_SRCS = tests/test_controller.c src/collector.c src/controller.c

# Исполняемые файлы
TARGET = procmon
TEST_TARGET = unit_tests

# Флаги для отладки с AddressSanitizer (поиск утечек памяти)
ASAN_FLAGS = -fsanitize=address,undefined -g

.PHONY: all clean test asan caps run

# Сборка по умолчанию (просто команда `make`)
all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) $(SRCS) -o $(TARGET) $(LDFLAGS)

# Сборка и запуск модульных тестов (`make test`)
test: $(TEST_SRCS)
	$(CC) $(CFLAGS) $(TEST_SRCS) -o $(TEST_TARGET)
	./$(TEST_TARGET)

# Сборка с проверкой утечек памяти (`make asan`)
asan: $(SRCS)
	$(CC) $(CFLAGS) $(ASAN_FLAGS) $(SRCS) -o $(TARGET) $(LDFLAGS)

# Выдача прав Linux Capabilities (`make caps`)
caps: $(TARGET)
	sudo setcap cap_sys_ptrace,cap_dac_read_search,cap_kill+ep ./$(TARGET)

# Сборка и немедленный запуск (`make run`)
run: $(TARGET)
	./$(TARGET)

# Очистка скомпилированных файлов (`make clean`)
clean:
	rm -f $(TARGET) $(TEST_TARGET)
