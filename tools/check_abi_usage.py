#!/usr/bin/env python3
"""Fail the build if the add-on source calls a Dear ImGui function-table entry that returns a struct
(ImVec2 / ImVec4 / ImTextureRef ...) by value.

Why: ReShade 6.8.0 is built with MSVC. For x86, MSVC returns a class with user-provided constructors
(ImVec2 has them) through a hidden pointer, while mingw g++ returns an 8-byte struct in EDX:EAX.
Calling such an entry from a mingw add-on would corrupt the stack. Entries returning void / bool /
int / float / pointers / references are fine (same registers on both compilers).

Usage: check_abi_usage.py <reshade_overlay.hpp> <source.cpp> [...]

0.2.0-preview6 misc group: a second pass over every src/*.cpp and src/*.h next to the first source file. The ReShade self-test
(misc_game.h) is the first code that calls ReShade API virtual methods; a virtual method that RETURNS a handle (an 8-byte struct
such as resource / effect_technique) or a struct (resource_desc ...) is called with a hidden return pointer by MSVC but returns
in EDX:EAX with g++, so calling one would corrupt the stack. The pass derives the list of such methods from the API headers
next to reshade_overlay.hpp (`virtual <handle-or-struct> name(`), fails if it differs from the reviewed list below (a header
update must be looked at), and fails if any source calls one of them (or the inline get_current_back_buffer, which calls
get_back_buffer).
"""
import re, sys, os, glob

table_hdr = open(sys.argv[1]).read()
body = table_hdr.split('struct imgui_function_table_')[1].split('};')[0]
bad = set()
for m in re.finditer(r'^\s*([A-Za-z_][\w:<>\s\*&]*?)\(\*(\w+)\)\(', body, re.M):
    ret, name = m.group(1).strip(), m.group(2)
    if ret in ('ImVec2', 'ImVec4', 'ImTextureRef', 'ImColor') :
        bad.add(name)
# the ImGui:: wrapper names (entries like Foo2 are the second overload of Foo)
wrappers = set(re.sub(r'\d+$', '', n) for n in bad)
print('table entries returning a struct by value (%d):' % len(bad), ', '.join(sorted(bad)))
ok = True
for src in sys.argv[2:]:
    text = open(src).read()
    text = re.sub(r'//.*', '', text)
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    for w in sorted(wrappers):
        if re.search(r'ImGui::%s\s*\(' % re.escape(w), text):
            print('FAIL: %s calls ImGui::%s (struct return by value)' % (src, w))
            ok = False
    for m in re.finditer(r'ImGui::(\w+)\s*\(', text):
        pass
# 0.2.0-preview7 (MIN-7): every source given (the add-on is several translation units now; it was the one watchmen_menu.cpp)
used = sorted(set(n for src in sys.argv[2:] for n in re.findall(r'ImGui::(\w+)\s*\(', open(src).read())))
print('ImGui functions used:', ', '.join(used))
# 0.2.0-preview7 (review finding MIN-4): the input list must hold every .cpp / .h of the source folder (the folder of the first
# source) that calls ImGui:: (comments included, like `grep -l 'ImGui::'`): a hand-written list once missed cam_ui.h
_given = set(os.path.abspath(f) for f in sys.argv[2:])
_imgui_dir = os.path.dirname(os.path.abspath(sys.argv[2]))
_imgui_files = sorted(f for f in glob.glob(os.path.join(_imgui_dir, '*.cpp')) + glob.glob(os.path.join(_imgui_dir, '*.h'))
                      if 'ImGui::' in open(f, encoding='utf-8', errors='replace').read())
_missing = [os.path.basename(f) for f in _imgui_files if os.path.abspath(f) not in _given]
for f in _missing:
    print('FAIL: %s calls ImGui:: but is not in the list of files to check' % f)
    ok = False
print('ImGui coverage: %d file(s) in %s call ImGui::, %d of them checked' % (len(_imgui_files), os.path.basename(_imgui_dir), len(_imgui_files) - len(_missing)))
# ---- 0.2.0-preview6 misc group: ReShade API virtual methods that return a handle or a struct
import os, glob
REVIEWED = {'get_back_buffer', 'find_uniform_variable', 'find_texture_variable', 'find_technique',
            'get_resource_desc', 'get_resource_from_view', 'get_resource_view_desc'}
INLINE = {'get_current_back_buffer'}   # inline wrapper around get_back_buffer
RET_TYPES = ('resource|resource_view|effect_technique|effect_texture_variable|effect_uniform_variable|pipeline|pipeline_layout|'
             'sampler|query_heap|descriptor_table|descriptor_heap|fence|resource_desc|resource_view_desc|sampler_desc')
hdr_dir = os.path.dirname(os.path.abspath(sys.argv[1]))
derived = set()
for h in glob.glob(os.path.join(hdr_dir, 'reshade_api*.hpp')):
    for m in re.finditer(r'virtual\s+(?:api::)?(%s)\s+(\w+)\s*\(' % RET_TYPES, open(h).read()):
        derived.add(m.group(2))
print('ReShade API virtual methods returning a handle / struct (derived from the headers, %d):' % len(derived), ', '.join(sorted(derived)))
if derived != REVIEWED:
    print('FAIL: the derived list differs from the reviewed list: new %s, gone %s (a ReShade header update: review the ABI)' %
          (sorted(derived - REVIEWED), sorted(REVIEWED - derived)))
    ok = False
banned = REVIEWED | INLINE
src_dir = os.path.dirname(os.path.abspath(sys.argv[2]))
files = sorted(set(glob.glob(os.path.join(src_dir, '*.cpp')) + glob.glob(os.path.join(src_dir, '*.h'))))
calls = 0
for src in files:
    text = open(src, encoding='utf-8', errors='replace').read()
    text = re.sub(r'//.*', '', text)
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    for m in re.finditer(r'(->|\.)\s*(%s)\s*\(' % '|'.join(sorted(banned)), text):
        print('FAIL: %s calls %s (a ReShade API method that returns a handle / struct: MSVC ABI mismatch)' % (os.path.basename(src), m.group(2)))
        ok = False
    calls += len(re.findall(r'(?:rt|dev|q|cmd|g_gpu_dev|runtime|device|queue)\s*->\s*\w+\s*\(', text))
print('ReShade API pass: %d source files checked, %d banned names, %d API member calls seen' % (len(files), len(banned), calls))
print('ABI usage check:', 'PASSED' if ok else 'FAILED')
sys.exit(0 if ok else 1)
