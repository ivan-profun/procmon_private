#ifndef UI_H
#define UI_H

#include "process.h"
#include "controller.h"

typedef struct {
    int selected_idx;
    int scroll_offset;
    SortColumn sort_col;
    SortOrder sort_order;
    char search_query[64];
    bool search_active;
    bool search_editing; // Режим живого ввода поискового запроса
    int refresh_ms;
    bool cpu_expanded;
} UIState;

void ui_init(void);
void ui_destroy(void);
void ui_render(const ProcessList *list, const SystemMetrics *sys, const size_t *visible_indices, size_t visible_count, UIState *state);
void ui_handle_mouse(UIState *state, size_t visible_count);
void ui_handle_search_key(UIState *state, int ch);
bool ui_prompt_kill(pid_t pid, const char *comm);
void ui_show_message(const char *msg, int delay_ms);

#endif
