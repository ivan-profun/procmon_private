#include "ui.h"
#include <ncurses.h>
#include <string.h>
#include <stdio.h>

void ui_init(void) {
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);
    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(1, COLOR_CYAN, -1);    // Заголовки
        init_pair(2, COLOR_GREEN, -1);   // Активный I/O
        init_pair(3, COLOR_YELLOW, -1);  // Защищенные процессы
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
    int height, width;
    getmaxyx(stdscr, height, width);
    if (height < 5) return;

    if (visible_count == 0) {
        state->selected_idx = 0;
        state->scroll_offset = 0;
    } else {
        if (state->selected_idx >= (int)visible_count) state->selected_idx = (int)visible_count - 1;
        if (state->selected_idx < 0) state->selected_idx = 0;
    }

    int visible_rows = height - 4;
    if (state->selected_idx < state->scroll_offset) {
        state->scroll_offset = state->selected_idx;
    }
    if (state->selected_idx >= state->scroll_offset + visible_rows) {
        state->scroll_offset = state->selected_idx - visible_rows + 1;
    }

    erase();

    // Шапка таблицы
    attron(A_BOLD | COLOR_PAIR(1));
    mvprintw(0, 0, "%-7s %-7s %-4s %-9s %-6s %-10s %-10s %-12s %-12s %s",
             "PID", "PPID", "ST", "RSS(KB)", "FDs", "RD(KB/s)", "WR(KB/s)", "rchar", "wchar", "COMMAND");
    attroff(A_BOLD | COLOR_PAIR(1));
    mvhline(1, 0, '-', width);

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

        // Формирование отступа для режима дерева (Tree View)
        char cmd_display[256];
        if (state->sort_mode == SORT_BY_TREE && p->tree_depth > 0) {
            int indent = (p->tree_depth > 12) ? 24 : p->tree_depth * 2;
            memset(cmd_display, ' ', (size_t)indent);
            snprintf(cmd_display + indent, sizeof(cmd_display) - (size_t)indent, "└─ %s", p->comm);
        } else {
            snprintf(cmd_display, sizeof(cmd_display), "%s", p->comm);
        }

        mvprintw(y, 0, "%-7d %-7d %-4c %-9ld %-6d %-10.1f %-10.1f %-12llu %-12llu %.*s",
                 p->pid, p->ppid, p->state, p->rss_kb, p->fd_count,
                 p->read_rate_kbs, p->write_rate_kbs, p->rchar, p->wchar,
                 width > 92 ? width - 92 : 10, cmd_display);

        attroff(A_REVERSE | COLOR_PAIR(2) | COLOR_PAIR(3));
    }

    // Нижняя панель статуса
    mvhline(height - 2, 0, '-', width);
    pid_t sel_pid = (visible_count > 0) ? list->items[visible_indices[state->selected_idx]].pid : -1;

    if (state->search_active) {
        mvprintw(height - 1, 0, "Найдено: %zu/%zu [Фильтр: %s] | Сорт: %s | [s]орт [t]дерево [k]убить [/]поиск [q]выход",
                 visible_count, list->count, state->search_query, sort_mode_name(state->sort_mode));
    } else {
        mvprintw(height - 1, 0, "Всего: %zu | PID: %d | Сорт: %s | [s]орт [t]дерево [k]убить [/]поиск [q]выход",
                 list->count, sel_pid, sort_mode_name(state->sort_mode));
    }
    clrtoeol();
    refresh();
}

void ui_prompt_search(UIState *state) {
    int height, width;
    getmaxyx(stdscr, height, width);
    (void)width;

    timeout(-1);
    echo();
    curs_set(1);

    mvprintw(height - 1, 0, "Поиск по COMMAND (Enter для сброса): ");
    clrtoeol();

    char buf[64] = {0};
    getnstr(buf, sizeof(buf) - 1);

    noecho();
    curs_set(0);

    if (strlen(buf) > 0) {
        strncpy(state->search_query, buf, sizeof(state->search_query) - 1);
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
    (void)width;

    timeout(-1);
    curs_set(1);
    mvprintw(height - 1, 0, "Уничтожить дерево процесса %d (%s)? [y/N]: ", pid, comm);
    clrtoeol();
    refresh();

    int ch = getch();
    curs_set(0);
    return (ch == 'y' || ch == 'Y');
}

void ui_show_message(const char *msg, int delay_ms) {
    int height, width;
    getmaxyx(stdscr, height, width);
    (void)width;

    mvprintw(height - 1, 0, "%s", msg);
    clrtoeol();
    refresh();
    napms(delay_ms);
}
