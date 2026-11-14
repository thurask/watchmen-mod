// level.h - Watchmen Menu: interface of level.cpp (unlock all abilities, checkpoint / level select, the post-update engine queue,
// teleport slots, void rescue and the launch recorder): the functions other translation units call. 0.2.0-preview7 (review
// finding MIN-7): made by the translation-unit split; the definitions and their comments are in level.cpp. Self-contained
// (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void unlock_undo(const Status &s, uintptr_t clm, const char *why);
void unlock_apply(const Status &s, uintptr_t clm);
const cp::Level *cp_level(int scene_id);
const cp::Checkpoint *cp_find(int32_t id, const cp::Level **lv = nullptr);
bool scene_ready(int game_mode, SceneObjs &o, char *why, size_t n);
int32_t saved_progress_cp(int game_mode);
const char *beyond_progress_note(int32_t id);
int active_hero_index(const Status &s);
bool player_locked(uintptr_t hero_entity);
const char *cp_name(int32_t id);
bool load_request(const Status &s, int kind, int32_t scene_id, int32_t cp_id);
void load_watch_tick();
bool tp_char_ok(const Hero &h, char *why, size_t n);
void __fastcall scene_update_hook(void *scene, void *edx);
bool eng_hook_install();
void eng_hook_remove();
bool eng_push(const EngReq &r);
bool quat_ok(const float q[4]);
bool read_orient(uintptr_t entity, float q[4]);
void tp_save(const Status &s, int slot);
bool tp_go(const Status &s, int slot, int32_t cp_id);
bool quick_jump(const Status &s, int32_t cp_id);
void eng_report(const Status &s);
bool read_game_time(float &gt);
uintptr_t phys_members(uintptr_t e);
void void_reset(VoidHero &v, uintptr_t ent);
bool void_hero_protected(const Hero &h);
bool void_unavailable();
void void_step(const Status &s);
void flung_name(uintptr_t e, char *out, size_t n);
void kb_present(const Status &s);
void kb_log_summary(bool force);
