// meter.h - Watchmen Menu: interface of meter.cpp (infinite rage / charge (handler hooks, cost-store thunks)): the functions
// other translation units call. 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and
// their comments are in meter.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

bool hk_is_ai_partner(RCache &c, uintptr_t m);
bool meter_feature_check(char *why, size_t why_size);
bool meter_hooks_install();
int meter_hooks_uninstall();
void meter_log_summary(bool force);
void meter_apply(const Status &s);
