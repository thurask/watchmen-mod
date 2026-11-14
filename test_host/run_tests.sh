#!/bin/sh
# Offline tests under Wine (32-bit). Not the game: fake objects and fake code at the real addresses.
# Usage: test_host/run_tests.sh [<Enemies.fragment> <Sound.fragment> [<d3 dir>]]
#   <Enemies.fragment> <Sound.fragment>: the ORIGINAL Bordello files, extracted from the game's game.naz with watchmen-toolkit
#            (Levels/Game_Levels_Part2/Bordello/Gameplay/Enemies.fragment and Levels/Game_Levels_Part2/Bordello/Sound.fragment);
#            without them the Bordello hook runs on synthetic stand-ins (test_host/gen_fixtures.py --fragments)
#   <d3 dir> (optional): a folder with a real bordello_d3.block_h_z, bordello_d3.block_s_z and manifest.txt; without it the
#            Dominatrix_3 loader is tested on synthetic files only (make_d3_fixtures.py)
# Environment:
#   WM_EXE          the game's KapowMultiDEDRM.exe: the signatures and constants are compared with its bytes
#   WM_TOOLKIT_DIR  a watchmen-toolkit checkout: 'watchmen savemeta' cross-checks the C++ profile writer's output
#   CXX, CC, JOBS, WINEPREFIX as usual
# Full run: with WM_EXE and WM_TOOLKIT_DIR both set, every input is required: a missing exe, toolkit or fragment is a FAIL line
# and a failed run. Otherwise each missing input gives a "SKIPPED:" line naming what to supply, and the result line says the run
# was partial. The profile and ReShade fixtures are always synthetic (test_host/gen_fixtures.py).
set -eu
cd "$(dirname "$0")/.."
FULL=0
[ -n "${WM_EXE:-}" ] && [ -n "${WM_TOOLKIT_DIR:-}" ] && FULL=1
TK=${WM_TOOLKIT_DIR:-}
[ -n "$TK" ] && TK=$(cd "$TK" 2>/dev/null && pwd || printf %s "$TK")   # absolute: the tests run from build/test
EXE=${WM_EXE:-}
[ -n "$EXE" ] && case "$EXE" in /*) ;; *) EXE=$(pwd)/$EXE ;; esac
SKIPS=0
CXX=${CXX:-i686-w64-mingw32-g++}
OUT=build/test
mkdir -p $OUT
FLAGS="-std=c++17 -O2 -Wno-attributes -fno-exceptions -fno-rtti -mincoming-stack-boundary=2 -Icompat -Ithird_party/reshade/include -Ithird_party/imgui -static -static-libgcc -static-libstdc++"
# 0.2.0-preview6 misc group: the stub's fake ReShade runtime / device / queue / command list (default overrides generated from the API headers)
mkdir -p $OUT/gen
python3 test_host/gen_fake_api.py third_party/reshade/include $OUT/gen/fake_reshade_api.inc
$CXX $FLAGS -I$OUT -shared -o $OUT/reshade_stub.dll test_host/reshade_stub.cpp
# 0.2.0-preview7 (review finding MIN-7): the self-test DLL is built from the same translation units as the release (tools/sources.sh),
# each compiled once with -DWM_SELFTEST into $OUT/obj, linked in the list order
. tools/sources.sh
rm -rf $OUT/obj && mkdir -p $OUT/obj
export CXX FLAGS OUT
for n in $WM_SOURCES; do echo "$n"; done | xargs -P ${JOBS:-2} -I{} sh -c '$CXX $FLAGS -DWM_SELFTEST -c -o $OUT/obj/{}.o src/{}.cpp'
OBJS=""
for n in $WM_SOURCES; do OBJS="$OBJS $OUT/obj/$n.o"; done
$CXX $FLAGS -DWM_SELFTEST -shared -o $OUT/watchmen_menu_selftest.dll $OBJS
# linked at 0x200000 (not 0x400000) so that its reserved .bss block covers the game's addresses from 0x43F000 up;
# SSE float math so that the host's float checks (x == 0.1f) compare floats, not x87 long doubles
$CXX $FLAGS -msse2 -mfpmath=sse -Wl,--image-base,0x200000 -Wl,--disable-dynamicbase -o $OUT/host.exe test_host/host.cpp
$CXX $FLAGS -Wall -msse2 -mfpmath=sse -o $OUT/core_test.exe test_host/core_test.cpp # 0.2.0-preview7 (the reference compare is SSE)
$CXX $FLAGS -Wall -o $OUT/profile_test.exe test_host/profile_test.cpp
$CXX $FLAGS -Wall -o $OUT/report_test.exe test_host/report_test.cpp
$CXX $FLAGS -Wall -o $OUT/cam_test.exe test_host/cam_test.cpp
$CXX $FLAGS -Wall -o $OUT/ov_test.exe test_host/ov_test.cpp # 0.2.0-preview6 overlays group
$CXX $FLAGS -Wall -o $OUT/phys_test.exe test_host/phys_test.cpp # 0.2.0-preview6 physics group
$CXX $FLAGS -Wall -o $OUT/ai_test.exe test_host/ai_test.cpp # 0.2.0-preview6 ai_heroes group
$CXX $FLAGS -Wall -o $OUT/rs_test.exe test_host/rs_test.cpp # 0.2.0-preview6 misc group
rm -rf $OUT/fixtures $OUT/pf $OUT/ptwork $OUT/rtwork $OUT/watchmen_menu_reports $OUT/rsbase
mkdir -p $OUT/fixtures $OUT/ptwork $OUT/rtwork
# synthetic profile and ReShade fixtures; synthetic Bordello fragments only when the real ones are not given
FRAGS_MISSING=""
if [ $# -ge 2 ] && [ -f "$1" ] && [ -f "$2" ]; then
	python3 test_host/gen_fixtures.py $OUT/fixtures
	cp "$1" $OUT/enemies.fragment
	cp "$2" $OUT/sound.fragment
else
	python3 test_host/gen_fixtures.py $OUT/fixtures --fragments
	cp $OUT/fixtures/enemies.fragment $OUT/fixtures/sound.fragment $OUT/
	if [ $# -ge 2 ]; then FRAGS_MISSING="$1 or $2 not found"; else FRAGS_MISSING="not given"; fi
fi
chmod u+w $OUT/fixtures/* $OUT/enemies.fragment $OUT/sound.fragment
cp build/watchmen_menu.addon32 $OUT/watchmen_menu_release.dll
rm -rf $OUT/watchmen_menu_data $OUT/d3_valid $OUT/d3_badsize $OUT/d3_nomarker $OUT/d3_pair $OUT/d3_badsha $OUT/d3_defect $OUT/d3_real
if [ $# -ge 3 ] && [ -n "$3" ]; then python3 test_host/make_d3_fixtures.py $OUT "$3"; else python3 test_host/make_d3_fixtures.py $OUT; fi
cd $OUT
rm -f watchmen_menu.log
export WINEDEBUG=-all WINEPREFIX=${WINEPREFIX:-$HOME/.wine32_wm} WINEARCH=win32
# 0.2.0-preview3: Wine maps non-ASCII Windows file names to the Unix locale's charset; the report test uses such names
export LANG=C.UTF-8 LC_ALL=C.UTF-8
rc=0
# report_missing <what> <supply>: a FAIL in a full run, a SKIPPED line otherwise
report_missing() {
	if [ $FULL = 1 ]; then echo "  FAIL : $1 (supply $2)"; rc=1
	else echo "SKIPPED: $1 (supply $2)"; SKIPS=$((SKIPS + 1)); fi
}
if [ -n "$FRAGS_MISSING" ]; then
	report_missing "the Bordello patch tables were run on synthetic fragments only, the original Enemies.fragment / Sound.fragment are $FRAGS_MISSING" \
		"both files, extracted from game.naz with watchmen-toolkit, as the first two arguments"
fi
echo "==== core_test (0.2.0-preview7: src/rcache.h, src/fbits.h) ===="
wine core_test.exe || rc=1
echo "==== check_addon.py nox87 negative test (0.2.0-preview7: an add-on function that reaches x87 code must fail the rule) ===="
rm -rf nox87_neg && mkdir -p nox87_neg
cat > nox87_neg/neg.c <<'CEOF'
__declspec(dllexport) const char *NAME = "nox87 negative test";
__declspec(dllexport) const char *DESCRIPTION = "nox87 negative test";
__declspec(dllexport) int AddonInit(void *a, void *b) { (void)a; (void)b; return 1; }
__declspec(dllexport) void AddonUninit(void *a, void *b) { (void)a; (void)b; }
__attribute__((noinline)) static int float_helper(unsigned bits) { float f; __builtin_memcpy(&f, &bits, 4); return f < 1.5f; }
__declspec(dllexport) int int_only(unsigned a, unsigned b) { return (int)(a ^ b) < 0; }
__declspec(dllexport) int calls_float(unsigned a) { return float_helper(a) + 1; }
__declspec(dllexport) void *g_cont;
__asm__(".text\n.globl _tail_ok\n_tail_ok:\n  pushl %ecx\n  popl %ecx\n  jmp *_g_cont\n"
	".globl _tail_ret\n_tail_ret:\n  pushl %ecx\n  popl %ecx\n  ret\n");
CEOF
CC=${CC:-i686-w64-mingw32-gcc}
if ! $CC -O2 -march=i686 -shared -o nox87_neg/neg.dll nox87_neg/neg.c > nox87_neg/cc.txt 2>&1; then
	echo "  FAIL : the negative-test DLL did not compile"; cat nox87_neg/cc.txt; rc=1
elif ! python3 ../../tools/check_addon.py nox87_neg/neg.dll nox87_neg/neg.dll int_only:nox87 > nox87_neg/pos.txt 2>&1; then
	echo "  FAIL : check_addon.py nox87 rejected an integer-only function"; cat nox87_neg/pos.txt; rc=1
elif python3 ../../tools/check_addon.py nox87_neg/neg.dll nox87_neg/neg.dll calls_float:nox87 > nox87_neg/neg.txt 2>&1; then
	echo "  FAIL : check_addon.py nox87 accepted a function that calls float code"; rc=1
elif grep -q "calls_float -> float_helper+0x" nox87_neg/neg.txt && grep -q "x87 instructions:" nox87_neg/neg.txt; then
	echo "  ok   : check_addon.py nox87 passes an integer-only function and fails one whose callee uses x87 ($(grep -o 'calls_float -> float_helper+0x[0-9A-F]*: [a-z0-9]*' nox87_neg/neg.txt | head -1))"
else
	echo "  FAIL : unexpected check_addon.py nox87 output"; cat nox87_neg/neg.txt; rc=1
fi
echo "==== check_addon.py tailjmp negative test (a thunk that returns with 'ret' must fail the indirect-jump rule) ===="
if [ ! -f nox87_neg/neg.dll ]; then
	echo "  FAIL : no negative-test DLL for the tailjmp rule"; rc=1
elif ! python3 ../../tools/check_addon.py nox87_neg/neg.dll nox87_neg/neg.dll tail_ok:tailjmp > nox87_neg/tpos.txt 2>&1; then
	echo "  FAIL : check_addon.py tailjmp rejected a thunk ending in 'jmp dword ptr [g_cont]'"; cat nox87_neg/tpos.txt; rc=1
elif python3 ../../tools/check_addon.py nox87_neg/neg.dll nox87_neg/neg.dll tail_ret:tailjmp > nox87_neg/tneg.txt 2>&1; then
	echo "  FAIL : check_addon.py tailjmp accepted a thunk ending in 'ret'"; rc=1
elif grep -Eq "(^| )_?tail_ret leaves with: ret \(want an indirect jmp" nox87_neg/tneg.txt; then
	echo "  ok   : check_addon.py tailjmp passes a thunk leaving through 'jmp dword ptr [...]' and fails one ending in 'ret'"
else
	echo "  FAIL : unexpected check_addon.py tailjmp output"; cat nox87_neg/tneg.txt; rc=1
fi
# the whole self-test twice: as KapowMultiDEDRM.exe here, then as the Steam retail KapowMulti.exe in a copy of this folder made before the
# first run (the self-test changes files in its folder)
rm -rf ../test_retail && mkdir ../test_retail && cp -a . ../test_retail/
wine host.exe selftest watchmen_menu_selftest.dll enemies.fragment sound.fragment || rc=1
echo "==== the same self-test as the Steam retail KapowMulti.exe (WM_SELFTEST_EXE=retail) ===="
(cd ../test_retail && WM_SELFTEST_EXE=retail wine host.exe selftest watchmen_menu_selftest.dll enemies.fragment sound.fragment) || rc=1
wine host.exe unsupported watchmen_menu_release.dll || rc=1
echo "==== profile_test (kpw parser / writer, backup / restore file operations) ===="
wine profile_test.exe fixtures ptwork || rc=1
echo "==== report_test (0.2.0-preview3 'Send logs': report_fs.h on a fake game folder) ===="
wine report_test.exe rtwork || rc=1
echo "==== cam_test (0.2.0-preview6 camera math: src/cam.h) ===="
wine cam_test.exe || rc=1
echo "==== ov_test (0.2.0-preview6 overlays group: src/ov.h, src/controls.h, src/log_sites.h) ===="
wine ov_test.exe fixtures || rc=1
echo "==== phys_test (0.2.0-preview6 physics group: src/phys.h, src/phys_sigs.h) ===="
wine phys_test.exe || rc=1
echo "==== ai_test (0.2.0-preview6 ai_heroes group: src/ai.h, src/ai_anim_table.h, src/ai_sigs.h) ===="
# WM_EXE: the game exe (KapowMultiDEDRM.exe) for the signature and constant checks of ai_test and rs_test
if [ -z "$EXE" ] || [ ! -f "$EXE" ]; then
	if [ -n "$EXE" ]; then why="not found at $EXE"; else why="not given"; fi
	report_missing "exe byte checks: KapowMultiDEDRM.exe $why" "the game's KapowMultiDEDRM.exe as WM_EXE"
	wine ai_test.exe || rc=1
else
	wine ai_test.exe "$EXE" || rc=1
fi
echo "==== rs_test (0.2.0-preview6 misc group: src/rs_selftest.h, src/snd.h, src/misc_sigs.h) ===="
if [ -n "$EXE" ] && [ -f "$EXE" ]; then wine rs_test.exe fixtures "$EXE" || rc=1; else wine rs_test.exe fixtures || rc=1; fi
echo "==== check_abi_usage negative test (0.2.0-preview6 misc group: a source calling a struct-returning ReShade API method must fail) ===="
rm -rf abi_neg && mkdir -p abi_neg
printf 'static void f(reshade::api::effect_runtime *rt) { rt->get_hwnd(); auto t = rt->find_technique(nullptr, "x"); (void)t; }\n' > abi_neg/bad.h
printf '// fine\n' > abi_neg/main.cpp
if python3 ../../tools/check_abi_usage.py ../../third_party/reshade/include/reshade_overlay.hpp abi_neg/main.cpp > abi_neg/out.txt 2>&1; then
	echo "  FAIL : check_abi_usage.py accepted a call of find_technique"; rc=1
elif grep -q "FAIL: bad.h calls find_technique" abi_neg/out.txt && grep -q "derived from the headers, 7" abi_neg/out.txt; then
	echo "  ok   : check_abi_usage.py fails on rt->find_technique( and derives the same 7 struct-returning methods from the headers"
else
	echo "  FAIL : unexpected check_abi_usage.py output"; cat abi_neg/out.txt; rc=1
fi
echo "==== third_party hash check negative test (0.2.0-preview7, review finding MIN-12: build.sh step 0 must refuse a changed header) ===="
rm -rf tp_neg && mkdir -p tp_neg/third_party && cp ../../third_party/SOURCES.sha256 tp_neg/third_party/
(cd ../../third_party && sed 's/^[0-9a-f]*  //' SOURCES.sha256 | while read -r f; do mkdir -p "../build/test/tp_neg/third_party/$(dirname "$f")" && cp "$f" "../build/test/tp_neg/third_party/$f"; done)
if ! sh ../../tools/check_third_party.sh tp_neg/third_party > tp_neg/ok.txt 2>&1; then
	echo "  FAIL : check_third_party.sh refused the unchanged copy"; cat tp_neg/ok.txt; rc=1
else
	printf ' ' >> tp_neg/third_party/reshade/include/reshade_overlay.hpp
	if sh ../../tools/check_third_party.sh tp_neg/third_party > tp_neg/out.txt 2>&1; then
		echo "  FAIL : check_third_party.sh accepted a changed reshade_overlay.hpp"; rc=1
	elif grep -q "third_party hash mismatch" tp_neg/out.txt && grep -q "reshade/include/reshade_overlay.hpp: FAILED" tp_neg/out.txt && grep -q "12 files match" tp_neg/ok.txt; then
		echo "  ok   : check_third_party.sh passes the 12 reviewed files and refuses one changed byte (reshade/include/reshade_overlay.hpp: FAILED, 'third_party hash mismatch')"
	else
		echo "  FAIL : unexpected check_third_party.sh output"; cat tp_neg/out.txt; rc=1
	fi
fi
echo "==== check_abi_usage coverage negative test (0.2.0-preview7, review finding MIN-4: a file that calls ImGui:: left out of the list must fail) ===="
rm -rf abi_cov && mkdir -p abi_cov
printf 'static void f() { ImGui::Text("a"); }\n' > abi_cov/a.cpp
printf 'static void g() { ImGui::Text("b"); }\n' > abi_cov/forgotten_ui.h
printf '// no ImGui here\n' > abi_cov/plain.h
if python3 ../../tools/check_abi_usage.py ../../third_party/reshade/include/reshade_overlay.hpp abi_cov/a.cpp abi_cov/plain.h > abi_cov/out.txt 2>&1; then
	echo "  FAIL : check_abi_usage.py accepted a list without forgotten_ui.h"; rc=1
elif grep -q "FAIL: forgotten_ui.h calls ImGui:: but is not in the list of files to check" abi_cov/out.txt && grep -q "ImGui coverage: 2 file(s) in abi_cov call ImGui::, 1 of them checked" abi_cov/out.txt \
	&& python3 ../../tools/check_abi_usage.py ../../third_party/reshade/include/reshade_overlay.hpp abi_cov/a.cpp abi_cov/forgotten_ui.h abi_cov/plain.h > abi_cov/out2.txt 2>&1 \
	&& grep -q "ImGui coverage: 2 file(s) in abi_cov call ImGui::, 2 of them checked" abi_cov/out2.txt; then
	echo "  ok   : check_abi_usage.py fails when a file calling ImGui:: is not in its list (forgotten_ui.h) and passes with it"
else
	echo "  FAIL : unexpected check_abi_usage.py coverage output"; cat abi_cov/out.txt abi_cov/out2.txt; rc=1
fi
if [ -z "$TK" ] || [ ! -f "$TK/watchmen.py" ]; then
	if [ -n "$TK" ]; then why="not found at $TK"; else why="not given"; fi
	report_missing "toolkit cross-check: watchmen toolkit $why" "a watchmen-toolkit checkout as WM_TOOLKIT_DIR"
elif [ ! -f ptwork/cpp_edited.kpw ]; then
	echo "  FAIL : toolkit cross-check: profile_test.exe wrote no ptwork/cpp_edited.kpw"; rc=1
else
	echo "==== toolkit cross-check: watchmen savemeta on the C++ writer's edited PROGRESS.kpw ===="
	if python3 -I "$TK/watchmen.py" savemeta ptwork/cpp_edited.kpw ptwork/cpp_edited.json >/dev/null && python3 -I - ptwork/cpp_edited.json <<'PYEOF'
import json, sys
j = json.load(open(sys.argv[1]))
v = {r['property']: r.get('value') for r in j['records']}
ok = (j['trailing_bytes'] == 0 and all('raw_words' not in r for r in j['records'])
      and v['m_blevelcompletelist'] == [[7, 8, 9], [7, 8, 9], [7, 8, 9], [7]]
      and v['m_ilastcheckpoint'] == [999, 999, 999, 801] and v['m_inumcounterattacks'] == 12
      and v['m_itutorialsseenlistlist'] == [[]] and v['_eabilityunlockedlistlist'][0][15] is False
      and sum(v['_eabilityunlockedlistlist'][0]) == 5)
print('  %s: toolkit savemeta decodes the C++ writer output: 0 trailing bytes, completed [[7,8,9]x3,[7]], checkpoints [999,999,999,801], counter 12, tutorials reset, Rorschach PICKUP_1 locked' % ('ok   ' if ok else 'FAIL '))
sys.exit(0 if ok else 1)
PYEOF
	then :; else rc=1; fi
fi
echo "---- watchmen_menu.log written during the tests ----"
cat watchmen_menu.log | tr -d '\r'
if [ $rc != 0 ]; then echo "RESULT: TESTS FAILED"
elif [ $SKIPS != 0 ]; then echo "RESULT: PASSED, PARTIAL RUN ($SKIPS SKIPPED line(s): set WM_EXE and WM_TOOLKIT_DIR and give the fragments for a full run)"
else echo "RESULT: ALL TESTS PASSED"; fi
exit $rc
