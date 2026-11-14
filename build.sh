#!/bin/sh
# Build watchmen_menu.addon32 (32-bit ReShade add-on) with the mingw-w64 cross compiler.
# Needs: g++-mingw-w64-i686 and binutils-mingw-w64-i686 (Debian/Ubuntu: apt install g++-mingw-w64-i686),
#        python3 with pefile and capstone for the checks. No Microsoft tools or licences involved.
# 0.2.0-preview7 (review finding MIN-7): the add-on is about twenty translation units (tools/sources.sh). Each is compiled ONCE to
# build/obj/<name>.o (two at a time); the checked (unstripped, with a map) and the release (stripped) DLL are linked from the SAME
# objects in the fixed list order, so both have the same code. Every src/*.h is also compiled on its own (self-contained headers).
set -eu
cd "$(dirname "$0")"
CXX=${CXX:-i686-w64-mingw32-g++}
WINDRES=${WINDRES:-i686-w64-mingw32-windres}
JOBS=${JOBS:-2}
. tools/sources.sh
mkdir -p build/obj
rm -f build/obj/*.o build/BUILD_INFO.txt

# 0) the third-party headers are the reviewed ones (third_party/SOURCES.sha256: the ReShade and Dear ImGui submodules at their pinned
#    commits), and the toolchain is recorded: the release bytes are reproducible with THIS compiler / windres; another mingw release may legitimately
#    give other bytes. build/BUILD_INFO.txt gets the two version lines and, at the end, the release sha256.
sh tools/check_third_party.sh third_party || exit 1   # (cd third_party && sha256sum -c --quiet SOURCES.sha256)
CXX_VER=$("$CXX" --version | head -1)
WINDRES_VER=$("$WINDRES" --version | head -1)
echo "compiler: $CXX_VER"
echo "windres:  $WINDRES_VER"
printf 'compiler: %s\nwindres: %s\n' "$CXX_VER" "$WINDRES_VER" > build/BUILD_INFO.txt

# 1) source rule: never call an ImGui table entry that returns ImVec2/ImVec4 by value (see the script). 0.2.0-preview7: every
#    src/*.cpp and src/*.h (the list used to name ten files and missed cam_ui.h: review finding MIN-4); the script itself fails
#    when a file in that folder that calls ImGui:: is not in its input list
python3 tools/check_abi_usage.py third_party/reshade/include/reshade_overlay.hpp src/*.cpp src/*.h
#    0.2.0-preview6 misc group: the same script also derives the ReShade API methods that return a handle / struct from the headers
#    and fails on any call of one in src/ (see the script)

# 2) compile
#   -mincoming-stack-boundary=2 : the game (MSVC, 2009) calls our hook with only 4-byte stack alignment
#   -fno-exceptions -fno-rtti    : nothing C++-specific crosses the DLL boundary
#   -static*                     : no libstdc++/libgcc/winpthread DLLs needed on the user's PC
"$WINDRES" -F pe-i386 -i src/version.rc -o build/version.o
CFLAGS="-std=c++17 -O2 -Wall -Wno-attributes -fno-exceptions -fno-rtti \
  -mincoming-stack-boundary=2 -march=i686 -mtune=generic \
  -Icompat -Ithird_party/reshade/include -Ithird_party/imgui"
LFLAGS="-shared -static -static-libgcc -static-libstdc++ \
  -Wl,--subsystem,windows -Wl,--dynamicbase -Wl,--nxcompat -Wl,--no-insert-timestamp -Wl,--image-base,0x6F800000"
export CXX CFLAGS
#    2a) every header compiles on its own (MIN-7: self-contained headers; the include order is documented in src/wm_common.h)
ls src/*.h | xargs -P "$JOBS" -n 1 sh -c 'printf "#include \"%s\"\n" "$(basename "$1")" | $CXX $CFLAGS -Isrc -fsyntax-only -x c++ - || { echo "FAIL: $1 is not self-contained"; exit 1; }' sh
echo "self-contained headers: $(ls src/*.h | wc -l) checked"
#    2b) each translation unit once
for n in $WM_SOURCES; do echo "$n"; done | xargs -P "$JOBS" -I{} sh -c '$CXX $CFLAGS -c -o build/obj/{}.o src/{}.cpp'
OBJS=""
for n in $WM_SOURCES; do OBJS="$OBJS build/obj/$n.o"; done
#    2c) link twice from the same objects: with symbols (only for the checks below) and stripped (the release file)
"$CXX" $CFLAGS $LFLAGS -Wl,-Map,build/watchmen_menu.map -o build/watchmen_menu_unstripped.dll $OBJS build/version.o
"$CXX" $CFLAGS $LFLAGS -s -o build/watchmen_menu.addon32 $OBJS build/version.o
# 3) binary checks: exports, imports, calling conventions. Each hook must return like the game function it
#    stands in for: Fragment::ReadHeader (__thiscall, 1 arg) 'ret 4'; VertexBuffer_Dx9::ReadStream (__thiscall,
#    2 args) 'ret 8'; the two script handlers are cdecl ('ret'); the D3 path picker is __fastcall with both
#    arguments in registers ('ret'); the Evaluate filter is cdecl ('ret'). v0.1.3: the two rage / charge handler
#    hooks are cdecl like the script handlers they stand in for ('ret'); the cost-store filter is cdecl ('ret');
#    the four cost thunks are reached by 'call' and return with plain 'ret'. v0.2: the DecreaseHealth pre-hook is cdecl
#    like the handler it stands in for ('ret'); the stats callback is cdecl ('ret'; its thunk ends in 'jmp' to the
#    game's 'leave; ret'); the SceneNode::Update slot hook is __fastcall standing in for a __thiscall with no stack
#    arguments ('ret'). preview5: the four never-attack gates and the give_damage pre/post hook are cdecl like the
#    script handlers they stand in for ('ret'). 0.2.0-preview6 overlays group: the engine-log thunk stands in for the empty
#    cdecl stub 0x48D561 ('ret': the caller pops), its C capture is cdecl ('ret'), the two overlay callbacks are cdecl ('ret').
#    0.2.0-preview6 ai_heroes group: the react gate and the three log-sink pre-hooks are cdecl like the script handlers they stand in
#    for ('ret'). 0.2.0-preview18: the command_get_model pre-hook is cdecl like the handler it stands in for ('ret'); 0.2.0-preview19: the outfit-log call stands in for the thiscall 0x4B5FF7
#    (__fastcall, 'ret 4').
#    0.2.0-preview6 misc group: rs_api_get_api (cdecl C wrapper, 'ret') must call get_api as a thiscall through the vtable; the ReShade event
#    callbacks are cdecl free functions ('ret').
#    0.2.0-preview7 (review finding MIN-5): the cost-store filter and the Evaluate filter run inside thunks entered in the middle of a game
#    function, where the game owns the x87 stack: neither they nor any add-on function they call may contain an x87 instruction ('nox87').
#    The weapon-sweep pre-hook is cdecl ('ret'); the Evaluate and mouse-y thunks are entered by 'call' ('ret'); the stats exit thunk
#    and the Dominatrix_3 constructor stub leave through an indirect jump to a stored game address ('tailjmp').
python3 tools/check_addon.py build/watchmen_menu.addon32 build/watchmen_menu_unstripped.dll \
  "read_header_hook:ret 4" "vb_read_hook:ret 8" "setaggr_hook:ret" "setai_hook:ret" "eval_mind_filter:ret" \
  "rage_hook:ret" "elec_hook:ret" "meter_cost_store:ret" "cost_thunk_g1:ret" "cost_thunk_g2:ret" "cost_thunk_a1:ret" "cost_thunk_a2:ret" \
  "dh_hook:ret" "stats_on_decrease_health:ret" "scene_update_hook:ret" \
  "na_req_hook:ret" "na_may_hook:ret" "na_dc_hook:ret" "na_exec_hook:ret" "gd_hook:ret" \
  "d3_pick_path:ret" "on_present:ret" "exe_probe_present:ret" "on_open_overlay:ret" "draw_overlay:ret" \
  "wm_log_thunk:ret" "wm_log_capture:ret" "draw_world_osd:ret" "draw_world_event:ret" \
  "ai_react_hook:ret" "ai_fin_hook:ret" "ai_combo_hook:ret" "ai_throw_hook:ret" "gm_hook:ret" "gm_outfit_call:ret 4" \
  "rs_api_get_api:thiscall" "rs_api_get_api:ret" "ms_on_init_resource:ret" "ms_on_draw:ret" "ms_on_clear_ds:ret" "ms_on_render_technique:ret" \
  "sweep_hook:ret" "eval_thunk:ret" "mouse_y_thunk:ret" "stats_dh_exit_thunk:tailjmp" "d3_ctor_stub:tailjmp" \
  "meter_cost_store:nox87" "eval_mind_filter:nox87"
sha256sum build/watchmen_menu.addon32
printf 'sha256: %s\n' "$(sha256sum build/watchmen_menu.addon32 | cut -d' ' -f1)" >> build/BUILD_INFO.txt
