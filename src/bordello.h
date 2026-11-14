// bordello.h - Watchmen Menu: interface of bordello.cpp (the Bordello toggle (Fragment::ReadHeader slot), eyelash UVs, the
// Dominatrix_3 block loader, the skin check, soft eyelash edges): the functions other translation units call. 0.2.0-preview7
// (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in bordello.cpp.
// Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

void __fastcall read_header_hook(void *self, void *edx, void *stream);
bool swap_slot(uintptr_t slot, uintptr_t expected, uintptr_t replacement);
void __fastcall vb_read_hook(void *self, void *edx, void *stream, uint32_t *staging);
void lash_nomatch_note();
bool d3_site_is_ours();
bool ieq(const char *a, const char *b);
void d3_on_tick();
void d3_uninstall();
void d3_verify_start();
void d3_verify_stop();
void d3_counters_reset_seen();
void d3_report(bool bordello_on);
bool d3_dances_loaded(); // 0.2.0-preview23: the Bordello data in use has the cage-dance states 64 .. 66
bool d3_dancers_in_data(); // 0.2.0-preview24: the validated manifest lists dancer members
bool d3_fidgets_loaded();  // 0.2.0-preview25: the data in use has the Enemy04 idle / fidget states 90 .. 115
void d3_menu_tick(); // build 11
void bordello_set(bool on);
void read_header_hook_remove();
bool native_is(uintptr_t obj, uintptr_t type_global);
bool rd_cstr(uintptr_t p, char *out, size_t out_size);
char lower_c(char c);
const char *base_name(const char *p);
int tlist_read(uintptr_t list_obj, uintptr_t ti_global, uintptr_t *out, int max_out);
void read_names(uintptr_t model, Names &out);
void skin_check();
void lash_soft_step(uintptr_t clm, bool want);
