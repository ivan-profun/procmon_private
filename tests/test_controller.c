#include "controller.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static ProcessInfo make_proc(pid_t pid, pid_t ppid, const char *comm, long rss) {
    ProcessInfo p = {0};
    p.pid = pid;
    p.ppid = ppid;
    strncpy(p.comm, comm, sizeof(p.comm) - 1);
    p.rss_kb = rss;
    return p;
}

static void test_tree_hierarchy(void) {
    ProcessList list;
    process_list_init(&list);

    // Добавляем процессы вперемешку
    process_list_push(&list, make_proc(300, 200, "child_worker", 1024));
    process_list_push(&list, make_proc(100, 1,   "parent_app",   4096));
    process_list_push(&list, make_proc(200, 100, "mid_manager",  2048));

    controller_prepare_view(&list, SORT_BY_TREE);

    assert(list.count == 3);
    assert(list.items[0].pid == 100 && list.items[0].tree_depth == 0);
    assert(list.items[1].pid == 200 && list.items[1].tree_depth == 1);
    assert(list.items[2].pid == 300 && list.items[2].tree_depth == 2);

    process_list_free(&list);
    printf("[PASS] test_tree_hierarchy\n");
}

static void test_filter_and_sort(void) {
    ProcessList list;
    process_list_init(&list);

    process_list_push(&list, make_proc(10, 1, "bash", 5000));
    process_list_push(&list, make_proc(20, 1, "nginx", 15000));
    process_list_push(&list, make_proc(30, 1, "nginx-worker", 25000));

    controller_prepare_view(&list, SORT_BY_RSS);
    assert(list.items[0].pid == 30); // Максимальный RSS первый

    size_t found = 0;
    size_t *idx = controller_filter(&list, "nginx", &found);
    assert(found == 2);
    assert(list.items[idx[0]].pid == 30);
    assert(list.items[idx[1]].pid == 20);

    free(idx);
    process_list_free(&list);
    printf("[PASS] test_filter_and_sort\n");
}

int main(void) {
    test_tree_hierarchy();
    test_filter_and_sort();
    printf("Все модульные тесты успешно пройдены!\n");
    return 0;
}
