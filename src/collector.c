#define _GNU_SOURCE
#include "collector.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>
#include <ctype.h>
#include <limits.h>

static long get_page_size_kb(void) {
    static long page_kb = 0;
    if (page_kb == 0) {
        long ps = sysconf(_SC_PAGESIZE);
        page_kb = (ps > 0 ? ps : 4096) / 1024;
    }
    return page_kb;
}

void process_list_init(ProcessList *list) {
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void process_list_free(ProcessList *list) {
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

bool process_list_push(ProcessList *list, ProcessInfo info) {
    if (list->count >= list->capacity) {
        size_t new_cap = (list->capacity == 0) ? 256 : list->capacity * 2;
        ProcessInfo *tmp = realloc(list->items, new_cap * sizeof(ProcessInfo));
        if (!tmp) return false;
        list->items = tmp;
        list->capacity = new_cap;
    }
    list->items[list->count++] = info;
    return true;
}

static bool check_protected(pid_t pid, const char *comm) {
    if (pid <= 2) return true;
    const char *protected_names[] = {
        "systemd", "init", "kthreadd", "rcu_sched", "migration", "watchdog"
    };
    for (size_t i = 0; i < sizeof(protected_names)/sizeof(protected_names[0]); i++) {
        if (strcmp(comm, protected_names[i]) == 0) return true;
    }
    if (strncmp(comm, "kworker", 7) == 0 || strncmp(comm, "ksoftirqd", 9) == 0) {
        return true;
    }
    return false;
}

static void parse_stat(const char *proc_dir, ProcessInfo *info) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/stat", proc_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;

    char buf[1024];
    if (fgets(buf, sizeof(buf), f)) {
        // Имя процесса в /proc/[pid]/stat заключено в скобки (может содержать пробелы)
        char *lparen = strchr(buf, '(');
        char *rparen = strrchr(buf, ')');
        if (lparen && rparen && rparen > lparen) {
            size_t len = (size_t)(rparen - lparen - 1);
            if (len >= sizeof(info->comm)) len = sizeof(info->comm) - 1;
            memcpy(info->comm, lparen + 1, len);
            info->comm[len] = '\0';

            // Поля после закрывающей скобки: state ppid ... (19-е поле после state — rss)
            long rss_pages = 0;
            int parsed = sscanf(rparen + 2,
                "%c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %*u %*u %ld",
                &info->state, &info->ppid, &rss_pages);
            if (parsed >= 2) {
                info->rss_kb = (rss_pages > 0) ? (rss_pages * get_page_size_kb()) : 0;
            }
        }
    }
    fclose(f);
}

static int count_fds(const char *proc_dir) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/fd", proc_dir);
    DIR *d = opendir(path);
    if (!d) return -1;

    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] != '.') count++;
    }
    closedir(d);
    return count;
}

static void parse_io(const char *proc_dir, ProcessInfo *info) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/io", proc_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        unsigned long long val;
        if (sscanf(line, "rchar: %llu", &val) == 1) info->rchar = val;
        else if (sscanf(line, "wchar: %llu", &val) == 1) info->wchar = val;
        else if (sscanf(line, "read_bytes: %llu", &val) == 1) info->read_bytes = val;
        else if (sscanf(line, "write_bytes: %llu", &val) == 1) info->write_bytes = val;
    }
    fclose(f);
}

bool collector_snapshot(const char *proc_root, ProcessList *out_list) {
    process_list_init(out_list);
    DIR *dir = opendir(proc_root);
    if (!dir) return false;

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (!isdigit((unsigned char)entry->d_name[0])) continue;

        ProcessInfo info = {0};
        info.pid = atoi(entry->d_name);
        info.ppid = -1;
        info.state = '?';
        strcpy(info.comm, "?");

        char proc_dir[PATH_MAX];
        snprintf(proc_dir, sizeof(proc_dir), "%s/%d", proc_root, info.pid);

        parse_stat(proc_dir, &info);
        info.fd_count = count_fds(proc_dir);
        parse_io(proc_dir, &info);
        info.is_protected = check_protected(info.pid, info.comm);

        if (!process_list_push(out_list, info)) {
            closedir(dir);
            process_list_free(out_list);
            return false;
        }
    }
    closedir(dir);
    return true;
}

static int cmp_pid(const void *a, const void *b) {
    const ProcessInfo *pa = (const ProcessInfo *)a;
    const ProcessInfo *pb = (const ProcessInfo *)b;
    return (pa->pid > pb->pid) - (pa->pid < pb->pid);
}

void collector_calculate_deltas(ProcessList *curr, const ProcessList *prev, double dt_sec) {
    if (!prev || prev->count == 0 || dt_sec <= 0.001) return;

    // Предполагаем, что prev отсортирован по PID для бинарного поиска O(N log N)
    for (size_t i = 0; i < curr->count; i++) {
        ProcessInfo *c = &curr->items[i];
        ProcessInfo key = { .pid = c->pid };
        ProcessInfo *p = bsearch(&key, prev->items, prev->count, sizeof(ProcessInfo), cmp_pid);
        if (p) {
            if (c->read_bytes >= p->read_bytes) {
                c->read_rate_kbs = ((double)(c->read_bytes - p->read_bytes) / 1024.0) / dt_sec;
            }
            if (c->write_bytes >= p->write_bytes) {
                c->write_rate_kbs = ((double)(c->write_bytes - p->write_bytes) / 1024.0) / dt_sec;
            }
        }
    }
}
