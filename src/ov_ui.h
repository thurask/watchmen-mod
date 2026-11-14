// ov_ui.h - Watchmen Menu: interface of ov_ui.cpp (overlays group, overlay side): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in ov_ui.cpp.
// Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void draw_world(int src);
void draw_world_osd(reshade::api::effect_runtime *);
void draw_world_event(reshade::api::effect_runtime *);
void draw_world_overlays(const Status &s, char *buf, size_t bn);
void draw_engine_log(char *buf, size_t bn);
void draw_controls(char *buf, size_t bn);
void draw_probes_ov(char *buf, size_t bn);
