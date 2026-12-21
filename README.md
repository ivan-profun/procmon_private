# 1. Установка зависимостей (если еще не установлены)
sudo apt update && sudo apt install -y build-essential cmake libncurses-dev libcap2-bin

# 2. Конфигурация и сборка с проверкой утечек памяти (AddressSanitizer)
mkdir build && cd build
cmake -DENABLE_ASAN=ON ..
make -j$(nproc)

# 3. Запуск модульных тестов
ctest --output-on-failure

# 4. Настройка Linux Capabilities (чтобы видеть FDs и I/O всех процессов без sudo!)
sudo setcap cap_sys_ptrace,cap_dac_read_search,cap_kill+ep ./procmon

# 5. Запуск программы
./procmon
