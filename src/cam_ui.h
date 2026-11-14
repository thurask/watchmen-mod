// cam_ui.h - Watchmen Menu: interface of cam_ui.cpp (camera group, overlay side): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in
// cam_ui.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void draw_camera(const Status &s, char *buf, size_t bn);
void draw_probes_cam(char *buf, size_t bn);
