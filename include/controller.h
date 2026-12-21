#ifndef CONTROLLER_H
#define CONTROLLER_H

#include "process.h"
#include <stdbool.h>

typedef enum {
    COL_NONE = 0, // Режим дерева (Tree)
    COL_PID,
    COL_PPID,
    COL_STATE,
    COL_RSS,
    COL_FDS,
    COL_RD_RATE,
    COL_WR_RATE,
    COL_RCHAR,
    COL_WCHAR,
    COL_COMMAND
} SortColumn;

typedef enum {
    SORT_DIR_NONE = 0,
    SORT_DIR_ASC,
    SORT_DIR_DESC
} SortOrder;

typedef enum {
    KILL_OK = 0,
    KILL_ERR_SELF = -1,
    KILL_ERR_PROTECTED = -2,
    KILL_ERR_NOT_FOUND = -3,
    KILL_ERR_PERM = -4
} KillStatus;

// Сортировка списка по выбранному столбцу и направлению или построение дерева
void controller_prepare_view(ProcessList *list, SortColumn col, SortOrder order);

// Фильтрация по подстроке в имени команды
size_t *controller_filter(const ProcessList *list, const char *query, size_t *out_count);

// Безопасное уничтожение дерева процессов через pidfd
KillStatus controller_kill_tree(const ProcessList *list, pid_t target_pid);

#endif
