// report.h - Watchmen Menu: interface of report.cpp ('Send logs (make a report folder)'): the functions other translation units
// call. 0.2.0-preview7 (review finding MIN-7): made by the translation-unit split; the definitions and their comments are in
// report.cpp. Self-contained (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

std::wstring module_path(HMODULE m);
void report_start(const std::string &state, const char *how, int prof_idle, bool waited = false);
void report_wait_step(const Status &s);
void report_pressed(const Status &s, const char *how);
void report_poll();
void report_stop();
void report_open_folder();
