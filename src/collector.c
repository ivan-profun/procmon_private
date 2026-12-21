void collector_calculate_deltas(ProcessList *curr, const ProcessList *prev, double dt_sec) {
    if (!prev || dt_sec <= 0.001) return;

    for (size_t i = 0; i < curr->count; i++) {
        ProcessInfo *c = &curr->items[i];
        // Ищем процесс в предыдущем снимке (можно оптимизировать через бинарный поиск, т.к. PID отсортированы)
        for (size_t j = 0; j < prev->count; j++) {
            if (prev->items[j].pid == c->pid) {
                const ProcessInfo *p = &prev->items[j];
                if (c->read_bytes >= p->read_bytes) {
                    c->read_rate_kbs = ((c->read_bytes - p->read_bytes) / 1024.0) / dt_sec;
                }
                if (c->write_bytes >= p->write_bytes) {
                    c->write_rate_kbs = ((c->write_bytes - p->write_bytes) / 1024.0) / dt_sec;
                }
                break;
            }
        }
    }
}
