# tools/sources.sh - the add-on's translation units, in link order (0.2.0-preview7, review finding MIN-7). Sourced by build.sh and
# test_host/run_tests.sh: one list, so the release DLL and the self-test DLL are built from the same files. Each name is
# src/<name>.cpp; its interface header (if other units call it) is src/<name>.h; the shared base is src/wm_common.h.
WM_SOURCES="core exe_probe crash cheats hooks_enemy meter bordello level profile_game settings cam_game ov_game phys_game ai_game misc_game frame report overlay cam_ui ov_ui phys_ui ai_ui misc_ui addon_main"
