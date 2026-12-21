#ifndef PROCESS_H
#define PROCESS_H

#include <sys/types.h>
#include <stdbool.h>

typedef struct {
    pid_t pid;
    pid_t ppid;
    char comm[256];
    char state;
    
    // Память и ресурсы
    long rss_kb;
    int fd_count;
    
    // Сырые счетчики I/O
    unsigned long long rchar;
    unsigned long long wchar;
    unsigned long long read_bytes;
    unsigned long long write_bytes;
    
    // Вычисляемые дельты (байт/сек)
    double read_rate_kbs;
    double write_rate_kbs;
    
    // Для построения дерева в UI
    int tree_depth;
    bool is_protected;
} ProcessInfo;

typedef struct {
    ProcessInfo *items;
    size_t count;
    size_t capacity;
} ProcessList;

#endif
