// misc_ui.h - Watchmen Menu: interface of misc_ui.cpp (misc group, overlay side): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in
// misc_ui.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void draw_sound(char *buf, size_t bn);
void draw_mouse(char *buf, size_t bn); // 0.2.0-preview11
void draw_reshade_compat(reshade::api::effect_runtime *rt, char *buf, size_t bn);
void draw_probes_misc(char *buf, size_t bn);
