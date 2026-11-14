// overlay.h - Watchmen Menu: interface of overlay.cpp (the overlay (ImGui): every section except the five group sections): the
// functions other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the
// definitions and their comments are in overlay.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void text(const char *s);
void text_color(ImU32 col, const char *s);
void wrap_color(ImU32 col, const char *s);
void presets(const char *id, float *v, const float *vals, int n, bool *on = nullptr);
bool confirm_modal(const char *name, const char *msg, const char *ok_label);
void draw_overlay(reshade::api::effect_runtime *rt);
void draw_settings(reshade::api::effect_runtime *);
