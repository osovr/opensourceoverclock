// Long-term history file (Windows side). See hist.h.
#pragma once
#include "hist.h"
int hist_file_load(HistRec* out, int max);   // oldest first; records older than 90 days are dropped and the file is cut back to match
bool hist_file_append(const HistRec& r);
void hist_file_clear();
