// ai_ui.h - Watchmen Menu: interface of ai_ui.cpp (ai_heroes group, overlay side): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in ai_ui.cpp.
// Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void draw_ai(const Status &s, char *buf, size_t bn);
void draw_stats_ai(char *buf, size_t bn);
void draw_probes_ai(char *buf, size_t bn);
