// hooks_enemy.h - Watchmen Menu: interface of hooks_enemy.cpp (the enemy code hooks: passive / mood post-hooks, the ai_heroes
// react gate, never attack, combat (DecreaseHealth), knockback, session stats): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in
// hooks_enemy.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

int hlist_read(RCache &c, uintptr_t list, uintptr_t ti_global, uintptr_t *out, int max_out);
bool hk_eligible(RCache &c, uintptr_t e, uintptr_t &m);
bool passive_feature_check(char *why, size_t why_size);
bool passive_hooks_install();
int passive_hooks_uninstall();
void passive_merge_hook_saves(const uintptr_t *active, int n);
void passive_log_summary(bool force);
bool ai_react_install();
int ai_react_uninstall();
bool sweep_guard_install();  // 0.2.0-preview17 (TODO 1j)
bool gm_hook_install();      // 0.2.0-preview18 variant shuffle
int gm_hook_uninstall();
bool of_hook_install();   // 0.2.0-preview19 outfit log (read only)
int of_hook_uninstall();
void of_drain();
uintptr_t of_member_of(uintptr_t visual); // the member a visual took at its spawn (0 = not seen)
void gm_positions(char *out, size_t n); // the largest outfit collection seen and its picks per position
int sweep_guard_uninstall();
bool noatk_feature_check(char *why, size_t why_size);
bool noatk_hooks_install();
int noatk_hooks_uninstall();
void noatk_log_summary(bool force);
bool dh_hook_install();
int dh_hook_uninstall();
void dmg_log_summary(bool force);
void dmg_sync();
float clampf(float v, float lo, float hi, float dflt);
bool gd_hook_install();
int gd_hook_uninstall();
void kb_safe_drain();
void kb_sync();
bool ai_sinks_feature_check(char *why, size_t n);
bool ai_sinks_install();
int ai_sinks_uninstall();
void ai_stats_line(char *buf, size_t n);
bool stats_hook_install();
int stats_hook_uninstall();
void stats_reset();
void stats_log_line();
