// frame.h - Watchmen Menu: interface of frame.cpp (the per-frame step (game_step, STATUS line, Undo all, actions) and the physics
// budget indicator): the functions other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the
// translation-unit split; the definitions and their comments are in frame.cpp. Self-contained (build.sh compiles every src/*.h on
// its own).
#pragma once
#include "wm_common.h"

void phys_reset();
void log_status_line(const Status &s);
void on_present(reshade::api::command_queue *queue, reshade::api::swapchain *, const reshade::api::rect *, const reshade::api::rect *, uint32_t, const reshade::api::rect *);
bool on_open_overlay(reshade::api::effect_runtime *, bool open, reshade::api::input_source);
void on_destroy_swapchain(reshade::api::swapchain *, bool resize); // 0.2.0-preview15: the hang watchdog rests (crash.h)
void on_destroy_device(reshade::api::device *);
