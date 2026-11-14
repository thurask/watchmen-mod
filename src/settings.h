// settings.h - Watchmen Menu: interface of settings.cpp (hotkeys and the settings file watchmen_menu.ini): the functions other
// translation units call. 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their
// comments are in settings.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

const KeyDef *key_by_vk(uint8_t vk);
void binding_name(const Binding &b, char *out, size_t n);
const char *binding_refusal(const Binding &b);
bool key_down(int vk);
bool game_is_foreground();
void hk_reset_defaults();
void hotkeys_poll(const Status &s);
bool field_eq(const Settings &a, const Settings &b, const FieldDef &f);
int field_text(const Settings &st, const FieldDef &f, char *out, size_t n);
void ini_set_path(HMODULE self);
void ini_load();
void settings_scan_dirty();
void settings_sync_seen();
void settings_clean_init();
bool ini_save(const char *why, CleanMode mode = CleanMode::normal, bool sync = false);
void ini_poll(); // 0.2.0-preview7 (NIT-8): 'present': collect the writer thread's result, then a save that waited for it
void settings_apply_saved(const char *how);
void settings_first_frame(const Status &s);
void settings_drop_pending();
void settings_reset_all();
