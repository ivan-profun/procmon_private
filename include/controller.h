#ifndef CONTROLLER_H
#define CONTROLLER_H

#include "process.h"

typedef enum {
    SORT_BY_PID,
    SORT_BY_RSS,
    SORT_BY_FDS,
    SORT_BY_IO_READ,
    SORT_BY_IO_WRITE,
    SORT_BY_TREE
} SortMode;

typedef enum {
    KILL_OK = 0,
    KILL_ERR_SELF = -1,
    KILL_ERR_PROTECTED = -2,
    KILL_ERR_NOT_FOUND = -3,
    KILL_ERR_PERM = -4
} KillStatus;

// Сортировка списка или построение иерархического дерева
void controller_prepare_view(ProcessList *list, SortMode mode);

// Фильтрация по подстроке в имени команды (возвращает массив индексов)
size_t *controller_filter(const ProcessList *list, const char *query, size_t *out_count);

// Безопасное уничтожение дерева процессов через pidfd (SIGTERM -> SIGKILL)
KillStatus controller_kill_tree(const ProcessList *list, pid_t target_pid);

#endif
