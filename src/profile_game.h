// profile_game.h - Watchmen Menu: interface of profile_game.cpp (profile backup / restore and the save editor, game side): the
// functions other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the
// definitions and their comments are in profile_game.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void prof_classify(const Status &s, ProfGame &pg);
const char *prof_state_name(const ProfGame &pg);
void prof_eng_run(const EngReq &r, bool expired);
bool prof_busy();
int prof_find_backup(const char *name, bool allow_raw, pfs::BackupInfo &b, wchar_t *dir, size_t dn);
void prof_frame(const Status &s);
int prof_mask_of(int choice);
const char *prof_mask_text(int mask);
void prof_action(Action kind, int32_t a, int32_t b);
void prof_reset();
void prof_backup_stop(); // build 10: AddonUninit waits for a running backup worker
