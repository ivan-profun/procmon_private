#include "ui.h"
#include <ncurses.h>
#include <string.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

void ui_init(void) {
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);
    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(1, COLOR_CYAN, -1);
        init_pair(2, COLOR_GREEN, -1);
        init_pair(3, COLOR_YELLOW, -1);
    }
}

void ui_destroy(void) {
    endwin();
}

static const char *sort_mode_name(SortMode mode) {
    switch (mode) {
        case SORT_BY_PID:      return "PID";
        case SORT_BY_RSS:      return "RSS";
        case SORT_BY_FDS:      return "FDs";
        case SORT_BY_IO_READ:  return "IO Read";
        case SORT_BY_IO_WRITE: return "IO Write";
        case SORT_BY_TREE:     return "Tree";
        default:               return "PID";
    }
}

void ui_render(const ProcessList *list, const size_t *visible_indices, size_t visible_count, UIState *state) {
    // 1. Получаем реальные размеры окна напрямую из драйвера терминала (ioctl)
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0 && ws.ws_col > 0) {
        if (ws.ws_row != LINES || ws.ws_col != COLS) {
            resizeterm(ws.ws_row, ws.ws_col);
        }
    }

    int height, width;
    getmaxyx(stdscr, height, width);
    if (height < 6 || width < 20) return;

    // Оставляем безопасный запас снизу, чтобы эмулятор терминала Windows/WSL не скроллил экран
    int status_y = height - 1;
    int sep_y = height - 2;
    int visible_rows = height - 4;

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

    // Шапка таблицы
    char header[512];
    snprintf(header, sizeof(header), "%-7s %-7s %-4s %-9s %-6s %-10s %-10s %-12s %-12s %s",
             "PID", "PPID", "ST", "RSS(KB)", "FDs", "RD(KB/s)", "WR(KB/s)", "rchar", "wchar", "COMMAND");
    attron(A_BOLD | COLOR_PAIR(1));
    mvaddnstr(0, 0, header, width - 1);
    attroff(A_BOLD | COLOR_PAIR(1));

    mvhline(1, 0, '-', width - 1);

    // Строки процессов
    for (int row = 0; row < visible_rows && (row + state->scroll_offset) < (int)visible_count; row++) {
        int vis_pos = row + state->scroll_offset;
        size_t real_idx = visible_indices[vis_pos];
        const ProcessInfo *p = &list->items[real_idx];

        int y = row + 2;
        bool is_sel = (vis_pos == state->selected_idx);

        if (is_sel) attron(A_REVERSE);
        else if (p->is_protected) attron(COLOR_PAIR(3));
        else if (p->read_rate_kbs > 1.0 || p->write_rate_kbs > 1.0) attron(COLOR_PAIR(2));

        char cmd_display[320];
        if (state->sort_mode == SORT_BY_TREE && p->tree_depth > 0) {
            int indent = (p->tree_depth > 12) ? 24 : p->tree_depth * 2;
            memset(cmd_display, ' ', (size_t)indent);
            snprintf(cmd_display + indent, sizeof(cmd_display) - (size_t)indent, "└─ %s", p->comm);
        } else {
            snprintf(cmd_display, sizeof(cmd_display), "%s", p->comm);
        }

        char line_buf[512];
        snprintf(line_buf, sizeof(line_buf), "%-7d %-7d %-4c %-9ld %-6d %-10.1f %-10.1f %-12llu %-12llu %s",
                 p->pid, p->ppid, p->state, p->rss_kb, p->fd_count,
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

    char status_buf[512];
    if (state->search_active) {
        snprintf(status_buf, sizeof(status_buf), "Найдено: %zu/%zu [Фильтр: %s] | Сорт: %s | [s]орт [t]дерево [k]убить [/]поиск [q]выход",
                 visible_count, list->count, state->search_query, sort_mode_name(state->sort_mode));
    } else {
        snprintf(status_buf, sizeof(status_buf), "Всего: %zu | PID: %d | Сорт: %s | [s]орт [t]дерево [k]убить [/]поиск [q]выход",
                 list->count, sel_pid, sort_mode_name(state->sort_mode));
    }

    mvaddnstr(status_y, 0, status_buf, width - 1);
    clrtoeol();
    refresh();
}

void ui_prompt_search(UIState *state) {
    int height, width;
    getmaxyx(stdscr, height, width);

    timeout(-1);
    echo();
    curs_set(1);

    const char *prompt = "Поиск (Enter - сброс): ";
    mvaddnstr(height - 1, 0, prompt, width - 1);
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

    timeout(-1);
    curs_set(1);

    char prompt[256];
    snprintf(prompt, sizeof(prompt), "Уничтожить дерево процесса %d (%s)? [y/N]: ", pid, comm);
    mvaddnstr(height - 1, 0, prompt, width - 1);
    clrtoeol();
    refresh();

    int ch = getch();
    curs_set(0);
    return (ch == 'y' || ch == 'Y');
}

void ui_show_message(const char *msg, int delay_ms) {
    int height, width;
    getmaxyx(stdscr, height, width);

    mvaddnstr(height - 1, 0, msg, width - 1);
    clrtoeol();
    refresh();
    napms(delay_ms);
}
