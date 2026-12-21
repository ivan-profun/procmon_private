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
        .search_active = false,
        .refresh_ms = 1000,
        .cpu_expanded = false
    };

    ProcessList raw_list;
    process_list_init(&raw_list);

    ProcessList prev_list;
    process_list_init(&prev_list);

    SystemMetrics curr_sys = {0};
    SystemMetrics prev_sys = {0};

    double last_sample_time = get_monotonic_sec();
    bool force_sample = true;
    bool running = true;

    while (running) {
        double now = get_monotonic_sec();
        double elapsed_sec = now - last_sample_time;
        double target_sec = (double)state.refresh_ms / 1000.0;

        // 1. Сбор данных из /proc и расчёт скоростей только по таймеру (отвязано от кликов!)
        if (force_sample || elapsed_sec >= target_sec) {
            ProcessList new_list;
            if (collector_snapshot("/proc", &new_list)) {
                collector_system_metrics(&curr_sys, &prev_sys);
                prev_sys = curr_sys;

                ProcessList snapshot_copy;
                process_list_init(&snapshot_copy);
                for (size_t i = 0; i < new_list.count; i++) {
                    process_list_push(&snapshot_copy, new_list.items[i]);
                }

                if (!force_sample) {
                    collector_calculate_deltas(&new_list, &prev_list, elapsed_sec);
                }

                process_list_free(&prev_list);
                prev_list = snapshot_copy;

                process_list_free(&raw_list);
                raw_list = new_list;

                last_sample_time = now;
                force_sample = false;
            }
        }

        // 2. Копируем актуальный срез для сортировки/отображения без повторного чтения /proc
        ProcessList view_list;
        process_list_init(&view_list);
        for (size_t i = 0; i < raw_list.count; i++) {
            process_list_push(&view_list, raw_list.items[i]);
        }

        controller_prepare_view(&view_list, state.sort_col, state.sort_order);

        size_t visible_count = 0;
        size_t *visible_indices = controller_filter(&view_list,
            state.search_active ? state.search_query : NULL, &visible_count);

        ui_render(&view_list, &curr_sys, visible_indices, visible_count, &state);

        // Вычисляем оставшееся время до следующего планового обновления
        double after_render = get_monotonic_sec();
        int wait_ms = (int)((target_sec - (after_render - last_sample_time)) * 1000.0);
        if (wait_ms < 20) wait_ms = 20;
        timeout(wait_ms);

        int ch = getch();
        if (ch == KEY_MOUSE) {
            ui_handle_mouse(&state, visible_count);
        } else if (ch == KEY_RESIZE) {
            clearok(stdscr, TRUE);
        } else if (ch == KEY_UP) {
            if (state.selected_idx > 0) state.selected_idx--;
        } else if (ch == KEY_DOWN) {
            if (state.selected_idx + 1 < (int)visible_count) state.selected_idx++;
        } else if (state.search_editing) {
            if (ch != ERR) {
                ui_handle_search_key(&state, ch);
            }
        } else {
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
                case '+':
                case '=':
                    if (state.refresh_ms < 10000) state.refresh_ms += 200;
                    break;
                case '-':
                case '_':
                    if (state.refresh_ms > 200) state.refresh_ms -= 200;
                    break;
                case 'c':
                case 'C':
                    state.cpu_expanded = !state.cpu_expanded;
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
                    state.search_editing = true;
                    state.search_active = true;
                    break;
                case 'k':
                case 'K':
                    if (visible_count > 0) {
                        const ProcessInfo *target = &view_list.items[visible_indices[state.selected_idx]];
                        if (ui_prompt_kill(target->pid, target->comm)) {
                            KillStatus st = controller_kill_tree(&view_list, target->pid);
                            if (st == KILL_OK) {
                                ui_show_message("Сигналы SIGTERM/SIGKILL отправлены дереву процессов.", 1000);
                                force_sample = true;
                            } else if (st == KILL_ERR_SELF) {
                                ui_show_message("Ошибка: запрещено завершать сам монитор.", 1200);
                            } else if (st == KILL_ERR_PROTECTED) {
                                ui_show_message("Ошибка: процесс защищен системой.", 1200);
                            } else if (st == KILL_ERR_PERM) {
                                ui_show_message("Ошибка: недостаточно прав (требуется sudo или CAP_KILL).", 1500);
                            }
                        }
                    }
                    break;
                default:
                    break;
            }
        }

        free(visible_indices);
        process_list_free(&view_list);
    }

    process_list_free(&raw_list);
    process_list_free(&prev_list);
    ui_destroy();
    return 0;
}