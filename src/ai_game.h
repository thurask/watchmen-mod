// ai_game.h - Watchmen Menu: interface of ai_game.cpp (ai_heroes group, game side): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in
// ai_game.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void ai_hook_post();
void ai_feature_check();
void ai_present(const Status &s);
bool ai_hk_fire(int i, char *what, size_t n, bool &toggled);
void ai_undo_all(const Status &s);
void ai_reset();
void ai_uninit();
std::string ai_report_text();
int ai_status_line(char *b, size_t n);
