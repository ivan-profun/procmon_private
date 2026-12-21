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

.PHONY: all clean test asan caps run run-cpu run-ram run-hdd run-stress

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

# Параметры нагрузки (по умолчанию выключено)
STRESS ?= none
STRESS_TIME ?= 60s

ifeq ($(STRESS),cpu)
	STRESS_CMD = stress-ng --cpu 4 --timeout $(STRESS_TIME)
else ifeq ($(STRESS),ram)
	STRESS_CMD = stress-ng --vm 2 --vm-bytes 1G --timeout $(STRESS_TIME)
else ifeq ($(STRESS),hdd)
	STRESS_CMD = stress-ng --hdd 2 --timeout $(STRESS_TIME)
else ifeq ($(STRESS),all)
	STRESS_CMD = stress-ng --cpu 4 --vm 2 --vm-bytes 512M --hdd 1 --timeout $(STRESS_TIME)
endif

# Сборка и запуск: стандартный (`make run`) или с флагом (`make run STRESS=cpu`)
run: $(TARGET)
ifdef STRESS_CMD
	@echo "Запуск с нагрузкой ($(STRESS)) на $(STRESS_TIME)..."
	@$(STRESS_CMD) >/dev/null 2>&1 & \
	STRESS_PID=$$!; \
	trap "kill $$STRESS_PID 2>/dev/null; pkill -9 stress-ng 2>/dev/null" EXIT INT TERM; \
	./$(TARGET)
else
	./$(TARGET)
endif

# Короткие алиасы для быстрого запуска под нагрузкой
run-cpu:
	@$(MAKE) run STRESS=cpu

run-ram:
	@$(MAKE) run STRESS=ram

run-hdd:
	@$(MAKE) run STRESS=hdd

run-stress:
	@$(MAKE) run STRESS=all

# Очистка скомпилированных файлов (`make clean`)
clean:
	rm -f $(TARGET) $(TEST_TARGET)
