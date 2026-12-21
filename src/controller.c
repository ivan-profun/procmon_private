#define _GNU_SOURCE
#include "controller.h"
#include <unistd.h>
#include <sys/syscall.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// Обертки над современными системными вызовами Linux (ядро 5.1+)
static int sys_pidfd_open(pid_t pid, unsigned int flags) {
    return syscall(SYS_pidfd_open, pid, flags);
}

static int sys_pidfd_send_signal(int pidfd, int sig, siginfo_t *info, unsigned int flags) {
    return syscall(SYS_pidfd_send_signal, pidfd, sig, info, flags);
}

// Сбор всех потомков в ширину (BFS) в памяти за O(N^2) по массиву в RAM (без системных вызовов!)
static size_t collect_subtree_pids(const ProcessList *list, pid_t root_pid, pid_t **out_pids) {
    pid_t *queue = malloc(list->count * sizeof(pid_t));
    bool *visited = calloc(list->count, sizeof(bool));
    size_t head = 0, tail = 0;

    queue[tail++] = root_pid;

    while (head < tail) {
        pid_t current = queue[head++];
        for (size_t i = 0; i < list->count; i++) {
            if (!visited[i] && list->items[i].ppid == current) {
                if (list->items[i].is_protected) continue; // Не трогаем системные
                visited[i] = true;
                queue[tail++] = list->items[i].pid;
            }
        }
    }

    free(visited);
    *out_pids = queue;
    return tail;
}

KillStatus controller_kill_tree(const ProcessList *list, pid_t target_pid) {
    if (target_pid == getpid()) return KILL_ERR_SELF;

    // Проверка на системный процесс
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i].pid == target_pid && list->items[i].is_protected) {
            return KILL_ERR_PROTECTED;
        }
    }

    pid_t *targets = NULL;
    size_t count = collect_subtree_pids(list, target_pid, &targets);
    if (count == 0) return KILL_ERR_NOT_FOUND;

    int *pidfds = malloc(count * sizeof(int));
    
    // 1. Атомарно захватываем дескрипторы процессов (защита от PID reuse)
    for (size_t i = 0; i < count; i++) {
        pidfds[i] = sys_pidfd_open(targets[i], 0);
    }

    // 2. Мягкое завершение (SIGTERM) от листьев к корню
    for (size_t i = count; i > 0; i--) {
        int fd = pidfds[i - 1];
        if (fd >= 0) {
            sys_pidfd_send_signal(fd, SIGTERM, NULL, 0);
        }
    }

    // 3. Даем процессам 150 мс на корректное освобождение ресурсов
    struct timespec ts = { .tv_sec = 0, .tv_nsec = 150000000L };
    nanosleep(&ts, NULL);

    // 4. Принудительное добивание (SIGKILL) тех, кто завис
    for (size_t i = count; i > 0; i--) {
        int fd = pidfds[i - 1];
        if (fd >= 0) {
            // Если процесс еще жив, отправляем SIGKILL
            sys_pidfd_send_signal(fd, SIGKILL, NULL, 0);
            close(fd);
        }
    }

    free(pidfds);
    free(targets);
    return KILL_OK;
}
