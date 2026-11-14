// exe_probe.h - Watchmen Menu: the read-only probe of an exe the build check does not recognise (exe_probe.cpp). Self-contained
// (build.sh compiles every src/*.h on its own).
#pragma once
#include "wm_common.h"

// AddonInit, unsupported exe only: resets the frame count, registers exe_probe_present for 'present' and writes the first PROBE
// block ("PROBE load:") at once. Nothing else is registered and nothing is installed.
void exe_probe_arm();
// AddonUninit: unregisters the callback if exe_probe_arm registered it.
void exe_probe_disarm();
// 'present' callback (unsupported exe only): at the first presented frame and again 300 frames later it writes the probe lines
// to watchmen_menu.log. Reads the exe image and the process's module list; writes no game memory and calls no game code.
void exe_probe_present(reshade::api::command_queue *, reshade::api::swapchain *, const reshade::api::rect *, const reshade::api::rect *, uint32_t,
	const reshade::api::rect *);

namespace exe_probe {
constexpr long kFirstFrame = 1;
constexpr long kSecondFrame = kFirstFrame + 300;
}
