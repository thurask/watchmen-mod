// cam_game.h - Watchmen Menu: interface of cam_game.cpp (camera group, game side): the functions other translation units call.
// 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in
// cam_game.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void cam_feature_check();
int32_t rd32(uintptr_t a, int32_t dflt = 0);
float rdf(uintptr_t a, float dflt = NAN);
uintptr_t list_at(uintptr_t list, int i);
uintptr_t player_manager();
HookHeroes hook_heroes();
void cam_hook_pre();
void cam_hook_post();
bool cam_photo_active();
void cam_present(const Status &s);
bool cam_hk_fire(int i, char *what, size_t n, bool &toggled);
void cam_undo_all(const Status &s);
void cam_reset();
void cam_uninit();
const char *cam_mouse_source();
void cam_set_world_pos(uintptr_t node, const float p[4]); // build 14: Transform::SetWorldPos (this = node + 0x58) // build 13: how photo mode / first person read the mouse (panel line)
int cam_status_line(char *b, size_t n);
