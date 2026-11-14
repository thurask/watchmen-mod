// cheats.h - Watchmen Menu: interface of cheats.cpp (the settings model and action queue, invulnerability, enemy mood (plain
// writes), game speed / freeze): the functions other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the
// translation-unit split; the definitions and their comments are in cheats.cpp. Self-contained (build.sh compiles every src/*.h
// on its own).
#pragma once
#include "wm_common.h"

int mind_mode(int mood);
const char *mood_name(int mood);
bool combat_active(const Settings &st);
bool kb_active(const Settings &st);
void push_action(Action a, int32_t x = 0, int32_t y = 0);
bool void_paused(uintptr_t e);
void invuln_apply(const Status &s, uintptr_t clm);
void invuln_undo(const Status &, uintptr_t clm);
void partner_invuln_apply(const Status &s);
void partner_invuln_undo(const Status &s);
bool is_boss(uintptr_t mem);
void passive_apply(const Status &s, uintptr_t clm, int mode);
void passive_undo(uintptr_t clm, int mode);
float speed_clamp(float v);
void time_apply(int game_mode, bool loading);
