#ifndef UI_H
#define UI_H

#include "process.h"
#include "controller.h"

typedef struct {
    int selected_idx;
    int scroll_offset;
    SortMode sort_mode;
    char search_query[64];
    bool search_active;
} UIState;

void ui_init(void);
void ui_destroy(void);
void ui_render(const ProcessList *list, const size_t *visible_indices, size_t visible_count, UIState *state);
void ui_prompt_search(UIState *state);
bool ui_prompt_kill(pid_t pid, const char *comm);
void ui_show_message(const char *msg, int delay_ms);

#endif
