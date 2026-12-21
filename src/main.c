#define _POSIX_C_SOURCE 200809L
#include "process.h"
#include "collector.h"
#include "controller.h"
#include "ui.h"
#include <ncurses.h>
#include <locale.h>
#include <stdlib.h>
#include <time.h>

static double get_monotonic_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int main(void) {
    setlocale(LC_ALL, "");
    ui_init();

    UIState state = {
        .selected_idx = 0,
        .scroll_offset = 0,
        .sort_col = COL_NONE,
        .sort_order = SORT_DIR_NONE,
        .search_query = "",
        .search_active = false
    };

    ProcessList prev_list;
    process_list_init(&prev_list);
    SystemMetrics prev_sys = {0};
    double last_time = get_monotonic_sec();

    const int refresh_ms = 1000;
    timeout(refresh_ms);

    bool running = true;
    while (running) {
        ProcessList curr_list;
        if (!collector_snapshot("/proc", &curr_list)) {
            break;
        }

        SystemMetrics curr_sys;
        collector_system_metrics(&curr_sys, &prev_sys);
        prev_sys = curr_sys;

        double now = get_monotonic_sec();
        double dt = now - last_time;
        last_time = now;

        ProcessList snapshot_for_next;
        process_list_init(&snapshot_for_next);
        for (size_t i = 0; i < curr_list.count; i++) {
            process_list_push(&snapshot_for_next, curr_list.items[i]);
        }

        collector_calculate_deltas(&curr_list, &prev_list, dt);
        process_list_free(&prev_list);
        prev_list = snapshot_for_next;

        controller_prepare_view(&curr_list, state.sort_col, state.sort_order);

        size_t visible_count = 0;
        size_t *visible_indices = controller_filter(&curr_list,
            state.search_active ? state.search_query : NULL, &visible_count);

        ui_render(&curr_list, &curr_sys, visible_indices, visible_count, &state);

        int ch = getch();
        switch (ch) {
            case 'q':
            case 'Q':
            case 27:
                if (state.search_active) {
                    state.search_active = false;
                    state.search_query[0] = '\0';
                } else {
                    running = false;
                }
                break;
            case KEY_MOUSE:
                ui_handle_mouse(&state, visible_count);
                break;
            case KEY_RESIZE:
                clearok(stdscr, TRUE);
                break;
            case KEY_UP:
                if (state.selected_idx > 0) state.selected_idx--;
                break;
            case KEY_DOWN:
                if (state.selected_idx + 1 < (int)visible_count) state.selected_idx++;
                break;
            case 't':
            case 'T':
                if (state.sort_col == COL_NONE || state.sort_order == SORT_DIR_NONE) {
                    state.sort_col = COL_PID;
                    state.sort_order = SORT_DIR_ASC;
                } else {
                    state.sort_col = COL_NONE;
                    state.sort_order = SORT_DIR_NONE;
                }
                state.selected_idx = 0;
                state.scroll_offset = 0;
                break;
            case 's':
            case 'S':
                state.sort_col = (state.sort_col + 1) % (COL_COMMAND + 1);
                state.sort_order = (state.sort_col == COL_NONE) ? SORT_DIR_NONE : SORT_DIR_DESC;
                break;
            case '/':
                ui_prompt_search(&state);
                timeout(refresh_ms);
                break;
            case 'k':
            case 'K':
                if (visible_count > 0) {
                    const ProcessInfo *target = &curr_list.items[visible_indices[state.selected_idx]];
                    if (ui_prompt_kill(target->pid, target->comm)) {
                        KillStatus st = controller_kill_tree(&curr_list, target->pid);
                        if (st == KILL_OK) {
                            ui_show_message("Сигналы SIGTERM/SIGKILL отправлены дереву процессов.", 1000);
                        } else if (st == KILL_ERR_SELF) {
                            ui_show_message("Ошибка: запрещено завершать сам монитор.", 1200);
                        } else if (st == KILL_ERR_PROTECTED) {
                            ui_show_message("Ошибка: процесс защищен системой.", 1200);
                        } else if (st == KILL_ERR_PERM) {
                            ui_show_message("Ошибка: недостаточно прав (требуется sudo или CAP_KILL).", 1500);
                        }
                    }
                    timeout(refresh_ms);
                }
                break;
            default:
                break;
        }

        free(visible_indices);
        process_list_free(&curr_list);
    }

    process_list_free(&prev_list);
    ui_destroy();
    return 0;
}