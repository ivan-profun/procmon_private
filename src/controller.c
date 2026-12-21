#define _GNU_SOURCE
#include "controller.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/syscall.h>
#include <time.h>
#include <errno.h>

static SortColumn g_sort_col = COL_PID;
static SortOrder g_sort_order = SORT_DIR_ASC;

static int sys_pidfd_open(pid_t pid, unsigned int flags) {
    return (int)syscall(SYS_pidfd_open, pid, flags);
}

static int sys_pidfd_send_signal(int pidfd, int sig, siginfo_t *info, unsigned int flags) {
    return (int)syscall(SYS_pidfd_send_signal, pidfd, sig, info, flags);
}

static int cmp_pid_asc(const void *a, const void *b) {
    const ProcessInfo *pa = a, *pb = b;
    return (pa->pid > pb->pid) - (pa->pid < pb->pid);
}

static int cmp_dynamic(const void *a, const void *b) {
    const ProcessInfo *pa = a, *pb = b;
    int res = 0;

    switch (g_sort_col) {
        case COL_PID:
            res = (pa->pid > pb->pid) - (pa->pid < pb->pid);
            break;
        case COL_PPID:
            res = (pa->ppid > pb->ppid) - (pa->ppid < pb->ppid);
            break;
        case COL_STATE:
            res = (pa->state > pb->state) - (pa->state < pb->state);
            break;
        case COL_CPU:
            res = (pa->cpu_percent > pb->cpu_percent) - (pa->cpu_percent < pb->cpu_percent);
            break;
        case COL_RSS:
            res = (pa->rss_kb > pb->rss_kb) - (pa->rss_kb < pb->rss_kb);
            break;
        case COL_FDS:
            res = (pa->fd_count > pb->fd_count) - (pa->fd_count < pb->fd_count);
            break;
        case COL_RD_RATE:
            res = (pa->read_rate_kbs > pb->read_rate_kbs) - (pa->read_rate_kbs < pb->read_rate_kbs);
            break;
        case COL_WR_RATE:
            res = (pa->write_rate_kbs > pb->write_rate_kbs) - (pa->write_rate_kbs < pb->write_rate_kbs);
            break;
        case COL_RCHAR:
            res = (pa->rchar > pb->rchar) - (pa->rchar < pb->rchar);
            break;
        case COL_WCHAR:
            res = (pa->wchar > pb->wchar) - (pa->wchar < pb->wchar);
            break;
        case COL_COMMAND:
            res = strcasecmp(pa->comm, pb->comm);
            break;
        default:
            res = (pa->pid > pb->pid) - (pa->pid < pb->pid);
            break;
    }

    if (res == 0) {
        res = (pa->pid > pb->pid) - (pa->pid < pb->pid);
    }
    return (g_sort_order == SORT_DIR_DESC) ? -res : res;
}

static void build_tree_dfs(const ProcessList *src, ProcessList *dst, bool *visited, pid_t parent_pid, int depth) {
    for (size_t i = 0; i < src->count; i++) {
        if (!visited[i] && src->items[i].ppid == parent_pid) {
            visited[i] = true;
            ProcessInfo item = src->items[i];
            item.tree_depth = depth;
            process_list_push(dst, item);
            build_tree_dfs(src, dst, visited, item.pid, depth + 1);
        }
    }
}

void controller_prepare_view(ProcessList *list, SortColumn col, SortOrder order) {
    if (!list || list->count == 0) return;

    qsort(list->items, list->count, sizeof(ProcessInfo), cmp_pid_asc);

    if (col == COL_NONE || order == SORT_DIR_NONE) {
        ProcessList tree;
        process_list_init(&tree);
        bool *visited = calloc(list->count, sizeof(bool));
        if (!visited) return;

        for (size_t i = 0; i < list->count; i++) {
            if (visited[i]) continue;
            bool has_parent = false;
            if (list->items[i].ppid > 0) {
                ProcessInfo key = { .pid = list->items[i].ppid };
                if (bsearch(&key, list->items, list->count, sizeof(ProcessInfo), cmp_pid_asc) != NULL) {
                    has_parent = true;
                }
            }
            if (!has_parent) {
                visited[i] = true;
                ProcessInfo root = list->items[i];
                root.tree_depth = 0;
                process_list_push(&tree, root);
                build_tree_dfs(list, &tree, visited, root.pid, 1);
            }
        }
        free(visited);
        free(list->items);
        *list = tree;
        return;
    }

    g_sort_col = col;
    g_sort_order = order;
    qsort(list->items, list->count, sizeof(ProcessInfo), cmp_dynamic);
}

size_t *controller_filter(const ProcessList *list, const char *query, size_t *out_count) {
    *out_count = 0;
    if (!list || list->count == 0) return NULL;

    size_t *indices = malloc(list->count * sizeof(size_t));
    if (!indices) return NULL;

    bool has_query = (query && query[0] != '\0');
    for (size_t i = 0; i < list->count; i++) {
        if (!has_query || strcasestr(list->items[i].comm, query) != NULL) {
            indices[(*out_count)++] = i;
        }
    }
    return indices;
}

static size_t collect_subtree(const ProcessList *list, pid_t root_pid, pid_t **out_pids) {
    pid_t *queue = malloc(list->count * sizeof(pid_t));
    bool *visited = calloc(list->count, sizeof(bool));
    if (!queue || !visited) {
        free(queue);
        free(visited);
        return 0;
    }

    size_t head = 0, tail = 0;
    queue[tail++] = root_pid;

    while (head < tail) {
        pid_t curr = queue[head++];
        for (size_t i = 0; i < list->count; i++) {
            if (!visited[i] && list->items[i].ppid == curr && list->items[i].pid != curr) {
                if (list->items[i].is_protected) continue;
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

    bool found = false;
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i].pid == target_pid) {
            if (list->items[i].is_protected) return KILL_ERR_PROTECTED;
            found = true;
            break;
        }
    }
    if (!found) return KILL_ERR_NOT_FOUND;

    pid_t *targets = NULL;
    size_t count = collect_subtree(list, target_pid, &targets);
    if (count == 0) return KILL_ERR_NOT_FOUND;

    int *pidfds = malloc(count * sizeof(int));
    if (!pidfds) {
        free(targets);
        return KILL_ERR_NOT_FOUND;
    }

    bool any_perm_err = false;
    for (size_t i = 0; i < count; i++) {
        pidfds[i] = sys_pidfd_open(targets[i], 0);
    }

    for (size_t i = count; i > 0; i--) {
        int fd = pidfds[i - 1];
        if (fd >= 0) {
            if (sys_pidfd_send_signal(fd, SIGTERM, NULL, 0) < 0 && errno == EPERM) {
                any_perm_err = true;
            }
        } else {
            if (kill(targets[i - 1], SIGTERM) < 0 && errno == EPERM) {
                any_perm_err = true;
            }
        }
    }

    struct timespec ts = { .tv_sec = 0, .tv_nsec = 150000000L };
    nanosleep(&ts, NULL);

    for (size_t i = count; i > 0; i--) {
        int fd = pidfds[i - 1];
        if (fd >= 0) {
            sys_pidfd_send_signal(fd, SIGKILL, NULL, 0);
            close(fd);
        } else {
            kill(targets[i - 1], SIGKILL);
        }
    }

    free(pidfds);
    free(targets);
    return any_perm_err ? KILL_ERR_PERM : KILL_OK;
}