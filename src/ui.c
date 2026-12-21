#include "ui.h"
#include <ncurses.h>
#include <string.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef struct {
    SortColumn col;
    int start_x;
    int end_x;
    const char *label;
} ColumnHeader;

static const ColumnHeader COLUMNS[] = {
    { COL_PID,     0,   7,  "PID" },
    { COL_PPID,    8,  15,  "PPID" },
    { COL_STATE,   16, 19,  "ST" },
    { COL_CPU,     20, 27,  "CPU%" },
    { COL_RSS,     28, 37,  "RSS(KB)" },
    { COL_FDS,     38, 44,  "FDs" },
    { COL_RD_RATE, 45, 55,  "RD(KB/s)" },
    { COL_WR_RATE, 56, 66,  "WR(KB/s)" },
    { COL_RCHAR,   67, 79,  "rchar" },
    { COL_WCHAR,   80, 92,  "wchar" },
    { COL_COMMAND, 93, 300, "COMMAND" }
};

static int g_header_y = 2;
static int g_table_start_y = 4;
static int g_rate_minus_x = -1;
static int g_rate_plus_x = -1;
static int g_cpu_click_end_x = 34;

void ui_init(void) {
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);

    mousemask(BUTTON1_CLICKED | BUTTON1_PRESSED | BUTTON4_PRESSED | BUTTON5_PRESSED, NULL);
    mouseinterval(0);

    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(1, COLOR_CYAN, -1);
        init_pair(2, COLOR_GREEN, -1);
        init_pair(3, COLOR_YELLOW, -1);
        init_pair(4, COLOR_BLACK, COLOR_CYAN);
    }
}

void ui_destroy(void) {
    endwin();
}

static const char *sort_status_text(SortColumn col, SortOrder order) {
    if (col == COL_NONE || order == SORT_DIR_NONE) return "Tree";
    const char *name = "";
    for (size_t i = 0; i < sizeof(COLUMNS) / sizeof(COLUMNS[0]); i++) {
        if (COLUMNS[i].col == col) { name = COLUMNS[i].label; break; }
    }
    static char buf[32];
    snprintf(buf, sizeof(buf), "%s %s", name, (order == SORT_DIR_ASC) ? "▲" : "▼");
    return buf;
}

static void draw_bar_w(int y, int x, int bar_width, const char *label, double percent, const char *extra_info) {
    if (bar_width < 4) bar_width = 4;
    if (percent < 0.0) percent = 0.0;
    if (percent > 100.0) percent = 100.0;
    int filled = (int)((percent / 100.0) * bar_width);

    mvprintw(y, x, "%s [", label);
    attron(COLOR_PAIR(percent > 80.0 ? 3 : 2));
    for (int i = 0; i < bar_width; i++) {
        addch(i < filled ? '|' : ' ');
    }
    attroff(COLOR_PAIR(2) | COLOR_PAIR(3));
    printw("] %5.1f%% %s", percent, extra_info);
}

static void adjust_refresh_rate(UIState *state, int delta_ms) {
    state->refresh_ms += delta_ms;
    if (state->refresh_ms < 200) state->refresh_ms = 200;
    if (state->refresh_ms > 10000) state->refresh_ms = 10000;
}

void ui_handle_mouse(UIState *state, size_t visible_count) {
    MEVENT event;
    if (getmouse(&event) != OK) return;

    int height, width;
    getmaxyx(stdscr, height, width);
    (void)width;

    if (event.bstate & BUTTON4_PRESSED) {
        if (state->selected_idx > 0) state->selected_idx--;
        return;
    }
    if (event.bstate & BUTTON5_PRESSED) {
        if (state->selected_idx + 1 < (int)visible_count) state->selected_idx++;
        return;
    }

    if (event.bstate & (BUTTON1_CLICKED | BUTTON1_PRESSED)) {
        // Клик по динамической области шкалы CPU в строке 0 -> открытие/закрытие шторки
        if (event.y == 0 && event.x >= 0 && event.x <= g_cpu_click_end_x) {
            state->cpu_expanded = !state->cpu_expanded;
            return;
        }
        if (event.y == g_header_y) {
            for (size_t i = 0; i < sizeof(COLUMNS) / sizeof(COLUMNS[0]); i++) {
                if (event.x >= COLUMNS[i].start_x && event.x <= COLUMNS[i].end_x) {
                    SortColumn clicked = COLUMNS[i].col;
                    if (state->sort_col != clicked) {
                        state->sort_col = clicked;
                        state->sort_order = SORT_DIR_ASC;
                    } else if (state->sort_order == SORT_DIR_ASC) {
                        state->sort_order = SORT_DIR_DESC;
                    } else {
                        state->sort_col = COL_NONE;
                        state->sort_order = SORT_DIR_NONE;
                    }
                    state->selected_idx = 0;
                    state->scroll_offset = 0;
                    break;
                }
            }
        } else if (event.y >= g_table_start_y && event.y < height - 3) {
            int clicked_row = (event.y - g_table_start_y) + state->scroll_offset;
            if (clicked_row >= 0 && clicked_row < (int)visible_count) {
                state->selected_idx = clicked_row;
            }
        } else if (event.y == height - 2) {
            if (g_rate_minus_x >= 0 && event.x >= g_rate_minus_x - 1 && event.x <= g_rate_minus_x + 1) {
                adjust_refresh_rate(state, -200);
            } else if (g_rate_plus_x >= 0 && event.x >= g_rate_plus_x - 1 && event.x <= g_rate_plus_x + 1) {
                adjust_refresh_rate(state, 200);
            }
        }
    }
}

void ui_render(const ProcessList *list, const SystemMetrics *sys, const size_t *visible_indices, size_t visible_count, UIState *state) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0 && ws.ws_col > 0) {
        if (ws.ws_row != LINES || ws.ws_col != COLS) {
            resizeterm(ws.ws_row, ws.ws_col);
        }
    }

    int height, width;
    getmaxyx(stdscr, height, width);
    if (height < 9 || width < 20) return;

    int status_y = height - 2;
    int sep_y = height - 3;

    // 1. Сетка ядер под шторкой: <=4 -> 2 в ряд, <=6 -> 3 в ряд, >=7 -> 4 в ряд
    int cols_per_row = 2;
    if (sys->core_count > 6) cols_per_row = 4;
    else if (sys->core_count > 4) cols_per_row = 3;
    if (width < 48) cols_per_row = 1;

    int core_rows = 0;
    if (state->cpu_expanded && sys->core_count > 0) {
        core_rows = (sys->core_count + cols_per_row - 1) / cols_per_row;
        int max_core_rows = (height - 8) / 2;
        if (max_core_rows < 1) max_core_rows = 1;
        if (core_rows > max_core_rows) core_rows = max_core_rows;
    }

    int cur_y = 0;
    erase();

    // 2. Верхняя панель: делим ширину на 3 части (если есть GPU) или на 2 части (CPU + RAM)
    const char *cpu_label = state->cpu_expanded ? "CPU [-]" : "CPU [+]";
    char mem_info[64];
    snprintf(mem_info, sizeof(mem_info), "(%.0f/%.0fM)", sys->mem_used_mb, sys->mem_total_mb);

    if (sys->gpu_available && width >= 90) {
        // 3 равные колонки: CPU | RAM | GPU
        int sect_w = (width - 1) / 3;
        g_cpu_click_end_x = sect_w - 2;

        int cpu_bar_w = sect_w - 18;
        int ram_bar_w = sect_w - 14 - (int)strlen(mem_info);
        draw_bar_w(cur_y, 0, cpu_bar_w, cpu_label, sys->cpu_usage_percent, "");
        draw_bar_w(cur_y, sect_w, ram_bar_w, "RAM", sys->mem_usage_percent, mem_info);

        char gpu_info[64] = {0};
        if (sys->gpu_mem_total_mb > 0.0) {
            snprintf(gpu_info, sizeof(gpu_info), "(%.0f/%.0fM)", sys->gpu_mem_used_mb, sys->gpu_mem_total_mb);
        }
        int gpu_bar_w = sect_w - 14 - (int)strlen(gpu_info);
        draw_bar_w(cur_y, sect_w * 2, gpu_bar_w, "GPU", sys->gpu_util_percent, gpu_info);
        cur_y++;
    } else if (width >= 60) {
        // 2 равные колонки: CPU | RAM (и отдельная строка для GPU, если окно узкое, но GPU есть)
        int sect_w = (width - 1) / 2;
        g_cpu_click_end_x = sect_w - 2;

        int cpu_bar_w = sect_w - 18;
        int ram_bar_w = sect_w - 14 - (int)strlen(mem_info);
        draw_bar_w(cur_y, 0, cpu_bar_w, cpu_label, sys->cpu_usage_percent, "");
        draw_bar_w(cur_y, sect_w, ram_bar_w, "RAM", sys->mem_usage_percent, mem_info);
        cur_y++;

        if (sys->gpu_available) {
            char gpu_info[96];
            if (sys->gpu_mem_total_mb > 0.0) {
                snprintf(gpu_info, sizeof(gpu_info), "(%.0f/%.0f MB) [%s]",
                         sys->gpu_mem_used_mb, sys->gpu_mem_total_mb, sys->gpu_name);
            } else {
                snprintf(gpu_info, sizeof(gpu_info), "[%s]", sys->gpu_name);
            }
            int gpu_bar_w = (width - 1) - 14 - (int)strlen(gpu_info);
            draw_bar_w(cur_y, 0, gpu_bar_w, "GPU", sys->gpu_util_percent, gpu_info);
            cur_y++;
        }
    } else {
        // Совсем узкое окно: только CPU на всю ширину
        g_cpu_click_end_x = width - 2;
        draw_bar_w(cur_y, 0, width - 19, cpu_label, sys->cpu_usage_percent, "");
        cur_y++;
    }

    // 3. Раскрытая шторка ядер с адаптивной шириной шкалы каждого ядра
    if (core_rows > 0) {
        int indent = 2;
        int avail_w = width - 1 - indent;
        int col_w = avail_w / cols_per_row;
        // На каждое ядро уходит "C00 [" (5) + "] 100.0% " (9) + отступ (2) = 16 символов
        int core_bar_w = col_w - 16;

        for (int r = 0; r < core_rows; r++) {
            for (int c = 0; c < cols_per_row; c++) {
                int core_idx = r * cols_per_row + c;
                if (core_idx >= sys->core_count) break;
                char clabel[16];
                snprintf(clabel, sizeof(clabel), "C%-2d", core_idx);
                draw_bar_w(cur_y, indent + c * col_w, core_bar_w, clabel, sys->core_usage_percent[core_idx], "");
            }
            cur_y++;
        }
    }

    mvhline(cur_y, 0, '=', width - 1);
    cur_y++;

    g_header_y = cur_y;
    g_table_start_y = g_header_y + 2;
    int visible_rows = sep_y - g_table_start_y;
    if (visible_rows < 1) visible_rows = 1;

    if (visible_count == 0) {
        state->selected_idx = 0;
        state->scroll_offset = 0;
    } else {
        if (state->selected_idx >= (int)visible_count) state->selected_idx = (int)visible_count - 1;
        if (state->selected_idx < 0) state->selected_idx = 0;
    }

    if (state->selected_idx < state->scroll_offset) {
        state->scroll_offset = state->selected_idx;
    }
    if (state->selected_idx >= state->scroll_offset + visible_rows) {
        state->scroll_offset = state->selected_idx - visible_rows + 1;
    }
    if (state->scroll_offset > (int)visible_count - visible_rows) {
        state->scroll_offset = (int)visible_count - visible_rows;
    }
    if (state->scroll_offset < 0) {
        state->scroll_offset = 0;
    }

    for (size_t i = 0; i < sizeof(COLUMNS) / sizeof(COLUMNS[0]); i++) {
        int x = COLUMNS[i].start_x;
        if (x >= width - 1) break;

        bool is_sorted = (state->sort_col == COLUMNS[i].col && state->sort_order != SORT_DIR_NONE);
        char col_title[32];
        if (is_sorted) {
            snprintf(col_title, sizeof(col_title), "%s%s",
                     COLUMNS[i].label, (state->sort_order == SORT_DIR_ASC) ? "▲" : "▼");
            attron(A_BOLD | COLOR_PAIR(4));
        } else {
            snprintf(col_title, sizeof(col_title), "%s", COLUMNS[i].label);
            attron(A_BOLD | COLOR_PAIR(1));
        }

        mvaddnstr(g_header_y, x, col_title, (width - 1) - x);
        attroff(A_BOLD | COLOR_PAIR(1) | COLOR_PAIR(4));
    }

    mvhline(g_header_y + 1, 0, '-', width - 1);

    for (int row = 0; row < visible_rows && (row + state->scroll_offset) < (int)visible_count; row++) {
        int vis_pos = row + state->scroll_offset;
        size_t real_idx = visible_indices[vis_pos];
        const ProcessInfo *p = &list->items[real_idx];

        int y = row + g_table_start_y;
        bool is_sel = (vis_pos == state->selected_idx);

        if (is_sel) attron(A_REVERSE);
        else if (p->is_protected) attron(COLOR_PAIR(3));
        else if (p->read_rate_kbs > 1.0 || p->write_rate_kbs > 1.0 || p->cpu_percent > 5.0) attron(COLOR_PAIR(2));

        char cmd_display[320];
        bool is_tree = (state->sort_col == COL_NONE || state->sort_order == SORT_DIR_NONE);
        if (is_tree && p->tree_depth > 0) {
            int indent = (p->tree_depth > 12) ? 24 : p->tree_depth * 2;
            memset(cmd_display, ' ', (size_t)indent);
            snprintf(cmd_display + indent, sizeof(cmd_display) - (size_t)indent, "└─ %s", p->comm);
        } else {
            snprintf(cmd_display, sizeof(cmd_display), "%s", p->comm);
        }

        char line_buf[512];
        snprintf(line_buf, sizeof(line_buf), "%-7d %-7d %-3c %-7.1f %-9ld %-6d %-10.1f %-10.1f %-12llu %-12llu %s",
                 p->pid, p->ppid, p->state, p->cpu_percent, p->rss_kb, p->fd_count,
                 p->read_rate_kbs, p->write_rate_kbs, p->rchar, p->wchar, cmd_display);

        mvaddnstr(y, 0, line_buf, width - 1);
        if (is_sel) {
            int cur_x = getcurx(stdscr);
            if (cur_x < width - 1) {
                mvhline(y, cur_x, ' ', (width - 1) - cur_x);
            }
        }

        attroff(A_REVERSE | COLOR_PAIR(2) | COLOR_PAIR(3));
    }

    mvhline(sep_y, 0, '-', width - 1);
    pid_t sel_pid = (visible_count > 0) ? list->items[visible_indices[state->selected_idx]].pid : -1;

    if (state->search_editing) {
        char edit_buf[256];
        snprintf(edit_buf, sizeof(edit_buf), "Поиск: %s_  (Найдено: %zu/%zu | Enter — зафиксировать, Esc — сброс)",
                 state->search_query, visible_count, list->count);
        attron(A_BOLD | COLOR_PAIR(1));
        mvaddnstr(status_y, 0, edit_buf, width - 1);
        attroff(A_BOLD | COLOR_PAIR(1));
        clrtoeol();
        g_rate_minus_x = -1;
        g_rate_plus_x = -1;
    } else {
        char rate_str[48];
        snprintf(rate_str, sizeof(rate_str), "Обн: %.1fс [-/+]", state->refresh_ms / 1000.0);
        int rate_len = 16;
        int rate_x = (width - 1) - rate_len;
        if (rate_x < 0) rate_x = 0;

        int left_max = (rate_x > 2) ? (rate_x - 2) : (width - 1);
        char left_buf[256];
        if (state->search_active) {
            snprintf(left_buf, sizeof(left_buf), "Найдено: %zu/%zu [%s] | Сорт: %s | [c]ядра [t]дерево [k]убить [/]поиск [q]выход",
                     visible_count, list->count, state->search_query, sort_status_text(state->sort_col, state->sort_order));
        } else {
            snprintf(left_buf, sizeof(left_buf), "Всего: %zu | PID: %d | Сорт: %s | [c]ядра [t]дерево [k]убить [/]поиск [q]выход",
                     list->count, sel_pid, sort_status_text(state->sort_col, state->sort_order));
        }

        mvaddnstr(status_y, 0, left_buf, left_max);
        clrtoeol();

        if (width > 35) {
            attron(A_BOLD | COLOR_PAIR(1));
            mvprintw(status_y, rate_x, "%s", rate_str);
            attroff(A_BOLD | COLOR_PAIR(1));
            g_rate_minus_x = rate_x + 11;
            g_rate_plus_x  = rate_x + 13;
        } else {
            g_rate_minus_x = -1;
            g_rate_plus_x = -1;
        }
    }

    move(height - 1, 0);
    clrtoeol();
    refresh();
}

void ui_handle_search_key(UIState *state, int ch) {
    if (ch == '\n' || ch == '\r' || ch == KEY_ENTER) {
        state->search_editing = false;
        state->search_active = (state->search_query[0] != '\0');
        return;
    }
    if (ch == 27) { // ESC — отмена и сброс фильтра
        state->search_editing = false;
        state->search_active = false;
        state->search_query[0] = '\0';
        state->selected_idx = 0;
        state->scroll_offset = 0;
        return;
    }
    if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
        size_t len = strlen(state->search_query);
        if (len > 0) {
            // Корректно удаляем целый UTF-8 символ (1 или 2 байта)
            while (len > 0 && (state->search_query[len - 1] & 0xC0) == 0x80) {
                state->search_query[--len] = '\0';
            }
            if (len > 0) {
                state->search_query[--len] = '\0';
            }
            state->selected_idx = 0;
            state->scroll_offset = 0;
        }
        return;
    }
    // Печатные символы (в ncurses коды специальных клавиш > 255, поэтому ch <= 255 безопасно)
    if (ch >= 32 && ch <= 255) {
        size_t len = strlen(state->search_query);
        if (len + 1 < sizeof(state->search_query)) {
            state->search_query[len] = (char)ch;
            state->search_query[len + 1] = '\0';
            state->search_active = true;
            state->selected_idx = 0;
            state->scroll_offset = 0;
        }
    }
}

bool ui_prompt_kill(pid_t pid, const char *comm) {
    int height, width;
    getmaxyx(stdscr, height, width);
    int status_y = height - 2;

    timeout(-1);
    curs_set(1);

    char prompt[256];
    snprintf(prompt, sizeof(prompt), "Уничтожить дерево процесса %d (%s)? [y/N]: ", pid, comm);
    mvaddnstr(status_y, 0, prompt, width - 1);
    clrtoeol();
    refresh();

    int ch = getch();
    curs_set(0);
    return (ch == 'y' || ch == 'Y');
}

void ui_show_message(const char *msg, int delay_ms) {
    int height, width;
    getmaxyx(stdscr, height, width);
    int status_y = height - 2;

    mvaddnstr(status_y, 0, msg, width - 1);
    clrtoeol();
    refresh();
    napms(delay_ms);
}