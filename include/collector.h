#ifndef COLLECTOR_H
#define COLLECTOR_H

#include "process.h"

bool collector_snapshot(const char *proc_root, ProcessList *out_list);
void collector_calculate_deltas(ProcessList *curr, const ProcessList *prev, double dt_sec);

// Сбор общей нагрузки CPU, RAM и GPU
void collector_system_metrics(SystemMetrics *curr, const SystemMetrics *prev);

#endif
