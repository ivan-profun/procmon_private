#ifndef PROCESS_H
#define PROCESS_H

#include <sys/types.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    pid_t pid;
    pid_t ppid;
    char comm[256];
    char state;
    
    // Память и дескрипторы
    long rss_kb;
    int fd_count;
    
    // Накопительные счетчики I/O
    unsigned long long rchar;
    unsigned long long wchar;
    unsigned long long read_bytes;
    unsigned long long write_bytes;
    
    // Скорости в реальном времени (KB/s)
    double read_rate_kbs;
    double write_rate_kbs;
    
    // Поля для иерархии и безопасности
    int tree_depth;
    bool is_protected;
} ProcessInfo;

typedef struct {
    ProcessInfo *items;
    size_t count;
    size_t capacity;
} ProcessList;

void process_list_init(ProcessList *list);
void process_list_free(ProcessList *list);
bool process_list_push(ProcessList *list, ProcessInfo info);

#endif
