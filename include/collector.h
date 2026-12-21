#ifndef COLLECTOR_H
#define COLLECTOR_H

#include "process.h"

// Собирает снимок процессов из указанной директории (обычно "/proc")
bool collector_snapshot(const char *proc_root, ProcessList *out_list);

// Вычисляет скорости чтения/записи на основе предыдущего снимка
void collector_calculate_deltas(ProcessList *curr, const ProcessList *prev, double dt_sec);

#endif
