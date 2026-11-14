// phys_ui.h - Watchmen Menu: interface of phys_ui.cpp (physics group, overlay side): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in
// phys_ui.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void draw_physics_pg(const Status &s, char *buf, size_t bn);
void draw_probes_pg(char *buf, size_t bn);
