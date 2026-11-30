// CPU benchmark: the Windows side (worker threads, the history file, saving a report). The logic is in bench.h.
#pragma once
#include "bench.h"

void bench_work_start(int threads);   // busy threads doing bench_batch; at most 64
u64 bench_work_count();               // batches done by all of them so far
void bench_work_stop();
i64 bench_now();                      // seconds since 1970 (UTC)
int bench_history_load(BenchRun* out, int max);   // oldest first; at most `max` newest
bool bench_history_add(const BenchRun& r);
void bench_history_clear();
// Writes a report file on the desktop (or the user's folder when there is no desktop) and returns its full path.
bool bench_save_file(const char* data, int n, const wchar_t* ext, i64 when, wchar_t* path, int cap);
