#define _GNU_SOURCE
#include "collector.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>
#include <ctype.h>

static long get_page_size_kb(void) {
    static long page_kb = 0;
    if (page_kb == 0) {
        long ps = sysconf(_SC_PAGESIZE);
        page_kb = (ps > 0 ? ps : 4096) / 1024;
    }
    return page_kb;
}

static long get_clk_tck(void) {
    static long tck = 0;
    if (tck == 0) {
        tck = sysconf(_SC_CLK_TCK);
        if (tck <= 0) tck = 100;
    }
    return tck;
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
    for (size_t i = 0; i < sizeof(protected_names) / sizeof(protected_names[0]); i++) {
        if (strcmp(comm, protected_names[i]) == 0) return true;
    }
    if (strncmp(comm, "kworker", 7) == 0 || strncmp(comm, "ksoftirqd", 9) == 0) {
        return true;
    }
    return false;
}

static void parse_stat(const char *proc_dir, ProcessInfo *info) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/stat", proc_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;

    char buf[1024];
    if (fgets(buf, sizeof(buf), f)) {
        char *lparen = strchr(buf, '(');
        char *rparen = strrchr(buf, ')');
        if (lparen && rparen && rparen > lparen) {
            size_t len = (size_t)(rparen - lparen - 1);
            if (len >= sizeof(info->comm)) len = sizeof(info->comm) - 1;
            memcpy(info->comm, lparen + 1, len);
            info->comm[len] = '\0';

            unsigned long long utime = 0, stime = 0;
            long rss_pages = 0;
            int parsed = sscanf(rparen + 2,
                "%c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %*d %*d %*u %*u %ld",
                &info->state, &info->ppid, &utime, &stime, &rss_pages);
            if (parsed >= 4) {
                info->cpu_ticks = utime + stime;
            }
            if (parsed >= 5) {
                info->rss_kb = (rss_pages > 0) ? (rss_pages * get_page_size_kb()) : 0;
            }
        }
    }
    fclose(f);
}

static int count_fds(const char *proc_dir) {
    char path[1024];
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
    char path[1024];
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

        char proc_dir[512];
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

    long tck = get_clk_tck();

    for (size_t i = 0; i < curr->count; i++) {
        ProcessInfo *c = &curr->items[i];
        ProcessInfo key = { .pid = c->pid };
        ProcessInfo *p = bsearch(&key, prev->items, prev->count, sizeof(ProcessInfo), cmp_pid);
        if (p) {
            if (c->cpu_ticks >= p->cpu_ticks) {
                double cpu_sec = (double)(c->cpu_ticks - p->cpu_ticks) / (double)tck;
                c->cpu_percent = (cpu_sec / dt_sec) * 100.0;
            }
            if (c->read_bytes >= p->read_bytes) {
                c->read_rate_kbs = ((double)(c->read_bytes - p->read_bytes) / 1024.0) / dt_sec;
            }
            if (c->write_bytes >= p->write_bytes) {
                c->write_rate_kbs = ((double)(c->write_bytes - p->write_bytes) / 1024.0) / dt_sec;
            }
        }
    }
}

static void read_gpu_metrics(SystemMetrics *m) {
    m->gpu_available = false;
    strcpy(m->gpu_name, "N/A");

    const char *cmd = NULL;
    if (access("/usr/lib/wsl/lib/nvidia-smi", X_OK) == 0) {
        cmd = "LD_LIBRARY_PATH=/usr/lib/wsl/lib /usr/lib/wsl/lib/nvidia-smi --query-gpu=name,utilization.gpu,memory.used,memory.total --format=csv,noheader,nounits 2>/dev/null";
    } else if (system("command -v nvidia-smi >/dev/null 2>&1") == 0) {
        cmd = "nvidia-smi --query-gpu=name,utilization.gpu,memory.used,memory.total --format=csv,noheader,nounits 2>/dev/null";
    }

    if (cmd) {
        FILE *fp = popen(cmd, "r");
        if (fp) {
            char line[256];
            if (fgets(line, sizeof(line), fp)) {
                char *tok_name  = strtok(line, ",");
                char *tok_util  = strtok(NULL, ",");
                char *tok_used  = strtok(NULL, ",");
                char *tok_total = strtok(NULL, ",");

                if (tok_name && tok_total) {
                    while (*tok_name == ' ') tok_name++;
                    m->gpu_available = true;
                    snprintf(m->gpu_name, sizeof(m->gpu_name), "%s", tok_name);

                    char *endptr;
                    if (tok_util) {
                        double u = strtod(tok_util, &endptr);
                        m->gpu_util_percent = (endptr != tok_util) ? u : 0.0;
                    }
                    if (tok_used) {
                        double mu = strtod(tok_used, &endptr);
                        m->gpu_mem_used_mb = (endptr != tok_used) ? mu : 0.0;
                    }
                    double mt = strtod(tok_total, &endptr);
                    m->gpu_mem_total_mb = (endptr != tok_total) ? mt : 0.0;
                }
            }
            pclose(fp);
            if (m->gpu_available) return;
        }
    }

    // Fallback для нативного Linux (AMD / Intel DRM sysfs)
    for (int card = 0; card < 4; card++) {
        char busy_path[128];
        snprintf(busy_path, sizeof(busy_path), "/sys/class/drm/card%d/device/gpu_busy_percent", card);
        FILE *f = fopen(busy_path, "r");
        if (f) {
            int busy = 0;
            if (fscanf(f, "%d", &busy) == 1) {
                m->gpu_available = true;
                snprintf(m->gpu_name, sizeof(m->gpu_name), "DRM GPU%d", card);
                m->gpu_util_percent = (double)busy;
            }
            fclose(f);

            char vram_used_path[128], vram_tot_path[128];
            snprintf(vram_used_path, sizeof(vram_used_path), "/sys/class/drm/card%d/device/mem_info_vram_used", card);
            snprintf(vram_tot_path, sizeof(vram_tot_path), "/sys/class/drm/card%d/device/mem_info_vram_total", card);
            FILE *fu = fopen(vram_used_path, "r");
            FILE *ft = fopen(vram_tot_path, "r");
            if (fu && ft) {
                unsigned long long u = 0, t = 0;
                if (fscanf(fu, "%llu", &u) == 1 && fscanf(ft, "%llu", &t) == 1) {
                    m->gpu_mem_used_mb = (double)u / (1024.0 * 1024.0);
                    m->gpu_mem_total_mb = (double)t / (1024.0 * 1024.0);
                }
            }
            if (fu) fclose(fu);
            if (ft) fclose(ft);
            if (m->gpu_available) return;
        }
    }
}

void collector_system_metrics(SystemMetrics *curr, const SystemMetrics *prev) {
    memset(curr, 0, sizeof(SystemMetrics));

    FILE *fstat = fopen("/proc/stat", "r");
    if (fstat) {
        char line[512];
        while (fgets(line, sizeof(line), fstat)) {
            if (strncmp(line, "cpu ", 4) == 0) {
                unsigned long long user = 0, nice = 0, sys = 0, idle = 0;
                unsigned long long iowait = 0, irq = 0, softirq = 0, steal = 0;
                if (sscanf(line + 4, "%llu %llu %llu %llu %llu %llu %llu %llu",
                           &user, &nice, &sys, &idle, &iowait, &irq, &softirq, &steal) >= 4) {
                    curr->idle_cpu_ticks = idle + iowait;
                    curr->total_cpu_ticks = user + nice + sys + idle + iowait + irq + softirq + steal;
                    if (prev && prev->total_cpu_ticks > 0 && curr->total_cpu_ticks > prev->total_cpu_ticks) {
                        unsigned long long t_diff = curr->total_cpu_ticks - prev->total_cpu_ticks;
                        unsigned long long i_diff = curr->idle_cpu_ticks - prev->idle_cpu_ticks;
                        curr->cpu_usage_percent = 100.0 * (double)(t_diff - i_diff) / (double)t_diff;
                    }
                }
            } else if (strncmp(line, "cpu", 3) == 0 && isdigit((unsigned char)line[3])) {
                int core_id = 0;
                unsigned long long user = 0, nice = 0, sys = 0, idle = 0;
                unsigned long long iowait = 0, irq = 0, softirq = 0, steal = 0;
                if (sscanf(line + 3, "%d %llu %llu %llu %llu %llu %llu %llu %llu",
                           &core_id, &user, &nice, &sys, &idle, &iowait, &irq, &softirq, &steal) >= 5) {
                    if (core_id >= 0 && core_id < MAX_CPU_CORES) {
                        curr->core_idle_ticks[core_id] = idle + iowait;
                        curr->core_total_ticks[core_id] = user + nice + sys + idle + iowait + irq + softirq + steal;
                        if (core_id + 1 > curr->core_count) {
                            curr->core_count = core_id + 1;
                        }
                        if (prev && prev->core_total_ticks[core_id] > 0 &&
                            curr->core_total_ticks[core_id] > prev->core_total_ticks[core_id]) {
                            unsigned long long t_diff = curr->core_total_ticks[core_id] - prev->core_total_ticks[core_id];
                            unsigned long long i_diff = curr->core_idle_ticks[core_id] - prev->core_idle_ticks[core_id];
                            curr->core_usage_percent[core_id] = 100.0 * (double)(t_diff - i_diff) / (double)t_diff;
                        }
                    }
                }
            } else if (strncmp(line, "cpu", 3) != 0) {
                break;
            }
        }
        fclose(fstat);
    }

    FILE *fmem = fopen("/proc/meminfo", "r");
    if (fmem) {
        char line[256];
        unsigned long long mem_total_kb = 0, mem_avail_kb = 0;
        while (fgets(line, sizeof(line), fmem)) {
            if (sscanf(line, "MemTotal: %llu kB", &mem_total_kb) == 1) continue;
            if (sscanf(line, "MemAvailable: %llu kB", &mem_avail_kb) == 1) continue;
        }
        fclose(fmem);
        if (mem_total_kb > 0) {
            curr->mem_total_mb = (double)mem_total_kb / 1024.0;
            curr->mem_used_mb = (double)(mem_total_kb - mem_avail_kb) / 1024.0;
            curr->mem_usage_percent = (curr->mem_used_mb / curr->mem_total_mb) * 100.0;
        }
    }

    read_gpu_metrics(curr);
}
