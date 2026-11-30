// Stability test: the Windows side (worker threads that check their own answers, and the Windows hardware-error count).
#pragma once
#include "stab.h"

// Starts `cpuThreads` threads doing checked CPU work, and (withRam) one thread cycling memory patterns over `ramMB` megabytes.
// Returns false if no thread could start. ramBytes (when not null) gets the size actually tested: 0 if the memory couldn't be reserved.
bool stab_run_start(int cpuThreads, bool withRam, int ramMB, u64* ramBytes);
void stab_run_stop();
bool stab_run_active();
void stab_run_counts(u64* cpuErr, u64* ramErr, u64* cpuBlocks, u64* ramPasses);
// Hardware errors (WHEA) Windows logged in the last `secs` seconds; -1 if the log couldn't be read.
int whea_count_recent(int secs);
