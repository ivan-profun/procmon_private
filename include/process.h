#ifndef PROCESS_H
#define PROCESS_H

#include <sys/types.h>
#include <stdbool.h>
#include <stddef.h>

#define MAX_CPU_CORES 128

typedef struct {
    pid_t pid;
    pid_t ppid;
    char comm[256];
    char state;

    long rss_kb;
    int fd_count;

    unsigned long long cpu_ticks;
    double cpu_percent;

    unsigned long long rchar;
    unsigned long long wchar;
    unsigned long long read_bytes;
    unsigned long long write_bytes;

    double read_rate_kbs;
    double write_rate_kbs;

    int tree_depth;
    bool is_protected;
} ProcessInfo;

typedef struct {
    ProcessInfo *items;
    size_t count;
    size_t capacity;
} ProcessList;

typedef struct {
    unsigned long long total_cpu_ticks;
    unsigned long long idle_cpu_ticks;
    double cpu_usage_percent;

    // Поядерная статистика CPU
    int core_count;
    unsigned long long core_total_ticks[MAX_CPU_CORES];
    unsigned long long core_idle_ticks[MAX_CPU_CORES];
    double core_usage_percent[MAX_CPU_CORES];

    double mem_total_mb;
    double mem_used_mb;
    double mem_usage_percent;

    bool gpu_available;
    char gpu_name[64];
    double gpu_util_percent;
    double gpu_mem_used_mb;
    double gpu_mem_total_mb;
} SystemMetrics;

void process_list_init(ProcessList *list);
void process_list_free(ProcessList *list);
bool process_list_push(ProcessList *list, ProcessInfo info);

#endif
