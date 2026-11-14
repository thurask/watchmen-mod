// ov_game.h - Watchmen Menu: interface of ov_game.cpp (overlays group, game side (world overlays, statistics, engine log)): the
// functions other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the
// definitions and their comments are in ov_game.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void ov_feature_check();
bool ov_type_name(uintptr_t e, char *out, size_t n);
void ov_anim(uintptr_t m, OvAnim &a);
int elog_restore_stale();
void ov_present(const Status &s);
bool ov_hk_fire(int i, char *what, size_t n, bool &toggled);
void ov_undo_all();
void ov_reset();
void ov_uninit();
std::string ov_report_text();
int ov_status_line(char *b, size_t n);
