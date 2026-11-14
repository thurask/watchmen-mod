// phys_game.h - Watchmen Menu: interface of phys_game.cpp (physics group, game side (with the PhysX 2.8.1 call layer)): the
// functions other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the
// definitions and their comments are in phys_game.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void pg_feature_check();
void pg_hook_post();
bool pg_fly_active();
void pg_present(const Status &s);
bool pg_hk_fire(int i, char *what, size_t n, bool &toggled);
bool pg_gun_turn(float yaw, float pitch, float roll, float dist); // 0.2.0-preview22: 'present' side
void pg_undo_all();
void pg_reset();
void pg_uninit();
std::string pg_report_text();
int phys_status_line(char *b, size_t n);
