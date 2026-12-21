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

// Запоминаем текущую Y-координату шапки таблицы для корректной обработки кликов мыши
static int g_header_y = 2;
static int g_table_start_y = 4;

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
    if (col == COL_NONE || order == SORT_DIR_NONE) return "Tree (Дерево)";
    const char *name = "";
    for (size_t i = 0; i < sizeof(COLUMNS) / sizeof(COLUMNS[0]); i++) {
        if (COLUMNS[i].col == col) { name = COLUMNS[i].label; break; }
    }
    static char buf[32];
    snprintf(buf, sizeof(buf), "%s %s", name, (order == SORT_DIR_ASC) ? "▲" : "▼");
    return buf;
}

static void draw_bar(int y, int x, const char *label, double percent, const char *extra_info) {
    int bar_width = 16;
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
        // Клик по шапке таблицы (динамическая позиция g_header_y)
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
        }
        // Клик по строке процесса (начинается с g_table_start_y)
        else if (event.y >= g_table_start_y && event.y < height - 3) {
            int clicked_row = (event.y - g_table_start_y) + state->scroll_offset;
            if (clicked_row >= 0 && clicked_row < (int)visible_count) {
                state->selected_idx = clicked_row;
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

    // Если GPU доступна — занимаем 2 строки сверху (CPU/RAM + GPU), иначе только 1 (CPU/RAM)
    int top_offset = sys->gpu_available ? 2 : 1;
    g_header_y = top_offset + 1;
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

    erase();

    // Строка 0: Общий CPU и RAM
    char mem_info[64];
    snprintf(mem_info, sizeof(mem_info), "(%.0f/%.0f MB)", sys->mem_used_mb, sys->mem_total_mb);
    draw_bar(0, 0, "CPU", sys->cpu_usage_percent, "");
    if (width > 65) {
        draw_bar(0, 32, "RAM", sys->mem_usage_percent, mem_info);
    }

    // Строка 1: Видеокарта (рисуем ТОЛЬКО если доступна)
    if (sys->gpu_available) {
        char gpu_info[128];
        if (sys->gpu_mem_total_mb > 0.0) {
            snprintf(gpu_info, sizeof(gpu_info), "(%.0f/%.0f MB) [%s]",
                     sys->gpu_mem_used_mb, sys->gpu_mem_total_mb, sys->gpu_name);
        } else {
            snprintf(gpu_info, sizeof(gpu_info), "[%s]", sys->gpu_name);
        }
        draw_bar(1, 0, "GPU", sys->gpu_util_percent, gpu_info);
    }

    mvhline(top_offset, 0, '=', width - 1);

    // Кликабельная шапка таблицы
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

    // Строки процессов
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

    // Нижняя панель статуса
    mvhline(sep_y, 0, '-', width - 1);
    pid_t sel_pid = (visible_count > 0) ? list->items[visible_indices[state->selected_idx]].pid : -1;

    if (state->search_active) {
        mvprintw(status_y, 0, "Найдено: %zu/%zu [Фильтр: %s] | Сорт: %s | Клик по шапке: сорт | [t]дерево [k]убить [/]поиск [q]выход",
                 visible_count, list->count, state->search_query, sort_status_text(state->sort_col, state->sort_order));
    } else {
        mvprintw(status_y, 0, "Всего: %zu | PID: %d | Сорт: %s | Клик по шапке: сорт | [t]дерево [k]убить [/]поиск [q]выход",
                 list->count, sel_pid, sort_status_text(state->sort_col, state->sort_order));
    }
    clrtoeol();
    move(height - 1, 0);
    clrtoeol();
    refresh();
}

void ui_prompt_search(UIState *state) {
    int height, width;
    getmaxyx(stdscr, height, width);
    int status_y = height - 2;

    timeout(-1);
    echo();
    curs_set(1);

    const char *prompt = "Поиск (Enter - сброс): ";
    mvaddnstr(status_y, 0, prompt, width - 1);
    clrtoeol();

    char buf[64] = {0};
    int max_input = width - (int)strlen(prompt) - 2;
    if (max_input > 63) max_input = 63;
    if (max_input > 0) {
        getnstr(buf, max_input);
    }

    noecho();
    curs_set(0);

    if (buf[0] != '\0') {
        snprintf(state->search_query, sizeof(state->search_query), "%s", buf);
        state->search_active = true;
    } else {
        state->search_query[0] = '\0';
        state->search_active = false;
    }
    state->selected_idx = 0;
    state->scroll_offset = 0;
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
