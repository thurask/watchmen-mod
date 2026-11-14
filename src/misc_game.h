// misc_game.h - Watchmen Menu: interface of misc_game.cpp (misc group, game / render side (sound toggles, ReShade self-test,
// probes M1 / M2)): the functions other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the
// translation-unit split; the definitions and their comments are in misc_game.cpp. Self-contained (build.sh compiles every
// src/*.h on its own).
#pragma once
#include "wm_common.h"

void snd_hook_post();
void ms_on_present(reshade::api::command_queue *q);
void ms_selftest_start(reshade::api::effect_runtime *rt);
void ms_overlay_frame(reshade::api::effect_runtime *rt);
void ms_input_test_start(reshade::api::effect_runtime *rt);
void ms_present(const Status &s);
void ms_feature_check();
bool ms_hk_fire(int i, char *what, size_t n, bool &toggled);
void ms_undo_all();
void ms_reset();
void ms_register_res_events();
void ms_uninit();
void ms_report_extra(std::vector<rep::Input::Extra> &extra);
std::string ms_report_text();
int snd_status_line(char *b, size_t n);
int mouse_y_uninstall(); // build 11
