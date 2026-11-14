#!/usr/bin/env python3
"""Static checks for a built ReShade add-on (32-bit PE DLL).

Usage: check_addon.py <release.addon32> [<unstripped.dll> <symbol>:<expected_ret> ...]

Checks:
  1. PE32, machine i386, DLL flag set.
  2. Exports AddonInit, AddonUninit, NAME, DESCRIPTION (undecorated); NAME/DESCRIPTION
     point at a pointer to a NUL-terminated string (what ReShade 6.8.0 reads with GetProcAddress).
  3. Imports only from DLLs present on every stock Windows 10/11 install.
  4. AddonInit / AddonUninit return with plain 'ret' (cdecl, as ReShade calls them).
  5. Optional: for each <symbol>:<n> in the unstripped build, the function returns with 'ret n'
     (e.g. the __fastcall wrapper that stands in for a __thiscall game method must 'ret 4').
  6. <symbol>:tailjmp - a thunk that leaves through an indirect jump to a stored game address ('jmp dword ptr [addr]') instead
     of returning: the first ret / jmp of a linear decode from its symbol must be that jump (a plain ':ret' check would decode
     past the thunk's end and report the next function's 'ret').
  7. 0.2.0-preview7 (review finding MIN-5): <symbol>:nox87 - the function (from its symbol to the next symbol of the unstripped
     COFF symbol table) and every function of the add-on's own .text it reaches with a direct call or jump (depth 4) contain no x87
     instruction (X87 below, plus any other mnemonic starting with 'f' except fxsave / fxrstor). For code that runs inside a thunk
     entered in the middle of a game function, where the game owns the x87 stack (the cost-store filter, the Evaluate filter).
"""
import struct, sys
import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_32

STOCK_DLLS = {"kernel32.dll", "msvcrt.dll", "user32.dll", "advapi32.dll", "ntdll.dll"}


def fail(msg):
    print("FAIL:", msg)
    sys.exit(1)


def exit_of(pe, va, maxlen=4096):
    """Disassemble linearly from va and return the first ret or jmp instruction text."""
    data = pe.get_memory_mapped_image()
    off = va - pe.OPTIONAL_HEADER.ImageBase
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    for ins in md.disasm(data[off:off + maxlen], va):
        if ins.mnemonic in ("ret", "jmp"):
            return ("%s %s" % (ins.mnemonic, ins.op_str)).strip()
    return None


def rets_of(pe, va, maxlen=4096):
    """Disassemble linearly from va and return the first ret instruction text."""
    data = pe.get_memory_mapped_image()
    off = va - pe.OPTIONAL_HEADER.ImageBase
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    for ins in md.disasm(data[off:off + maxlen], va):
        if ins.mnemonic == "ret":
            return ("ret " + ins.op_str).strip()
    return None


# every x87 / FPU-control mnemonic capstone can print (listed explicitly); fxsave / fxrstor only save and restore the state
X87 = {
    "f2xm1", "fabs", "fadd", "faddp", "fbld", "fbstp", "fchs", "fclex", "fnclex", "fcmovb", "fcmovbe", "fcmove", "fcmovnb", "fcmovnbe",
    "fcmovne", "fcmovnu", "fcmovu", "fcom", "fcomi", "fcomip", "fcompi", "fcomp", "fcompp", "fcos", "fdecstp", "fdiv", "fdivp", "fdivr",
    "fdivrp", "ffree", "ffreep", "fiadd", "ficom", "ficomp", "fidiv", "fidivr", "fild", "fimul", "fincstp", "finit", "fninit", "fist",
    "fistp", "fisttp", "fisub", "fisubr", "fld", "fld1", "fldcw", "fldenv", "fldl2e", "fldl2t", "fldlg2", "fldln2", "fldpi", "fldz",
    "fmul", "fmulp", "fnop", "fnsave", "fsave", "fnstcw", "fstcw", "fnstenv", "fstenv", "fnstsw", "fstsw", "fpatan", "fprem", "fprem1",
    "fptan", "frndint", "frstor", "fscale", "fsetpm", "fsin", "fsincos", "fsqrt", "fst", "fstp", "fstpnce", "fsub", "fsubp", "fsubr",
    "fsubrp", "ftst", "fucom", "fucomi", "fucomip", "fucompi", "fucomp", "fucompp", "fwait", "wait", "fxam", "fxch", "fxtract", "fyl2x",
    "fyl2xp1", "fdisi8087_nop", "feni8087_nop",
}
X87_OK = {"fxsave", "fxrstor", "fxsave64", "fxrstor64"}


def is_x87(mn):
    return mn in X87 or (mn.startswith("f") and mn not in X87_OK)


def nox87(pe, starts, va, text_lo, text_hi, depth=6):
    """x87 instructions in the function at va and in the add-on functions it calls / jumps to (depth).
    Returns (hits, visited, dropped): dropped lists what the rule could NOT inspect, and the caller fails on it (build 8, review A6):
    a direct call / jmp beyond the depth cap, or a function whose decode stopped before its end (capstone gave up on a byte
    sequence). Calls through pointers / imports are not followed (stated, accepted: the hooks call no function pointers)."""
    data = pe.get_memory_mapped_image()
    base = pe.OPTIONAL_HEADER.ImageBase
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    hits, seen, dropped = [], set(), []
    todo = [(va, 0, "")]
    while todo:
        f, d, path = todo.pop()
        if f in seen:
            continue
        seen.add(f)
        nxt = [a for a in starts if a > f]
        end = min(nxt) if nxt else text_hi
        name = starts.get(f, "0x%08X" % f)
        last_end = f
        for ins in md.disasm(data[f - base:end - base], f):
            last_end = ins.address + ins.size
            if is_x87(ins.mnemonic):
                hits.append("%s%s+0x%X: %s %s" % (path, name, ins.address - f, ins.mnemonic, ins.op_str))
            if ins.mnemonic in ("call", "jmp") and ins.op_str.startswith("0x"):
                t = int(ins.op_str, 16)
                if text_lo <= t < text_hi and not (f <= t < end):
                    if d >= depth:
                        dropped.append("%s%s+0x%X: %s to 0x%08X beyond depth %d" % (path, name, ins.address - f, ins.mnemonic, t, depth))
                        continue
                    s0 = max([a for a in starts if a <= t] or [t])
                    todo.append((s0 if s0 in starts else t, d + 1, path + name + " -> "))
        # the decode must reach the function's end (the next symbol); alignment padding (int3 / nop) after a 'ret' is fine
        if last_end < end:
            tail = data[last_end - base:end - base]
            if any(b not in (0xCC, 0x90) for b in tail):
                dropped.append("%s%s: decode stopped at +0x%X of 0x%X bytes" % (path, name, last_end - f, end - f))
    return hits, seen, dropped


def thiscall_shape(pe, va, maxlen=256):
    """'mov ecx, <reg>' then 'call/jmp dword ptr [<reg2> + N]' (the vtable slot), no push of ecx / the object in between and no
    'add esp' right after the call (the callee cleans the stack). Returns a text starting with 'thiscall ok' or the reason."""
    data = pe.get_memory_mapped_image()
    off = va - pe.OPTIONAL_HEADER.ImageBase
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    ins = list(md.disasm(data[off:off + maxlen], va))
    ecx_at = None
    for i, x in enumerate(ins):
        if x.mnemonic == "mov" and x.op_str.startswith("ecx,"):
            ecx_at = i
        if x.mnemonic in ("call", "jmp") and x.op_str.startswith("dword ptr [") and "+" in x.op_str:
            if ecx_at is None:
                return "no 'mov ecx, ...' before the vtable call"
            pushes = [y for y in ins[ecx_at:i] if y.mnemonic == "push"]
            if pushes:
                return "an argument is pushed between 'mov ecx' and the call: %s" % "; ".join(p.mnemonic + " " + p.op_str for p in pushes)
            if x.mnemonic == "call" and i + 1 < len(ins) and ins[i + 1].mnemonic == "add" and ins[i + 1].op_str.startswith("esp"):
                return "the caller pops arguments after the call (not thiscall)"
            return "thiscall ok: %s %s after mov ecx (%s)" % (x.mnemonic, x.op_str, ins[ecx_at].op_str)
        if x.mnemonic == "ret":
            break
    return "no call through a vtable slot found"


def main():
    path = sys.argv[1]
    pe = pefile.PE(path)
    ok = True
    if pe.FILE_HEADER.Machine != 0x14C:
        fail("machine is not i386")
    if not (pe.FILE_HEADER.Characteristics & 0x2000):
        fail("not a DLL")
    print("PE32 i386 DLL: ok; SizeOfImage 0x%X; DllCharacteristics 0x%X" % (
        pe.OPTIONAL_HEADER.SizeOfImage, pe.OPTIONAL_HEADER.DllCharacteristics))

    exports = {e.name.decode(): e.address for e in pe.DIRECTORY_ENTRY_EXPORT.symbols if e.name}
    print("exports:", ", ".join(sorted(exports)))
    for need in ("AddonInit", "AddonUninit", "NAME", "DESCRIPTION"):
        if need not in exports:
            fail("missing export " + need)
    base = pe.OPTIONAL_HEADER.ImageBase
    for s in ("NAME", "DESCRIPTION"):
        ptr = pe.get_dword_at_rva(exports[s])
        text = pe.get_string_at_rva(ptr - base)
        print("  %s -> %r" % (s, text.decode("latin-1")))
        if not text:
            fail(s + " does not point at a string")
    for f in ("AddonInit", "AddonUninit"):
        r = rets_of(pe, base + exports[f])
        print("  %s returns with: %s" % (f, r))
        if r != "ret":
            fail(f + " is not cdecl")

    print("imports:")
    for imp in pe.DIRECTORY_ENTRY_IMPORT:
        dll = imp.dll.decode()
        names = [i.name.decode() if i.name else "#%d" % i.ordinal for i in imp.imports]
        print("  %s (%d): %s" % (dll, len(names), " ".join(names)))
        if dll.lower() not in STOCK_DLLS:
            print("FAIL: non-stock import", dll)
            ok = False

    if len(sys.argv) > 2:
        dbg = sys.argv[2]
        import subprocess
        nm = subprocess.run(["i686-w64-mingw32-nm", "-C", dbg], capture_output=True, text=True).stdout
        syms = {}
        for line in nm.splitlines():
            parts = line.split(None, 2)
            if len(parts) == 3 and parts[1] in ('T', 't'):
                syms.setdefault(parts[2], int(parts[0], 16))
        pdbg = pefile.PE(dbg)
        t_rel = [x for x in pe.sections if x.Name.rstrip(b'\0') == b'.text'][0]
        t_dbg = [x for x in pdbg.sections if x.Name.rstrip(b'\0') == b'.text'][0]
        same = t_rel.get_data()[:t_rel.Misc_VirtualSize] == t_dbg.get_data()[:t_dbg.Misc_VirtualSize]
        print("  .text of release and checked build identical:", same)
        if not same:
            ok = False
        starts = {}
        for line in nm.splitlines():
            parts = line.split(None, 2)
            if len(parts) == 3 and parts[1] in ('T', 't'):
                a = int(parts[0], 16)
                if a not in starts or starts[a].startswith("."):  # a function name, not the section symbol at the same address
                    starts[a] = parts[2]
        t_lo = pdbg.OPTIONAL_HEADER.ImageBase + t_dbg.VirtualAddress
        t_hi = t_lo + t_dbg.Misc_VirtualSize
        for spec in sys.argv[3:]:
            sym, want = spec.rsplit(":", 1)
            if want == "nox87":
                hits = [k for k in syms if k == sym or k == "_" + sym or k.startswith("@" + sym + "@") or k.startswith(sym + "(")]
                if not hits:
                    print("FAIL: symbol not found", sym)
                    ok = False
                    continue
                x, seen, dropped = nox87(pdbg, starts, syms[hits[0]], t_lo, t_hi)
                print("  %s: %s (%d function(s) checked, direct calls followed to depth 6, every function decoded to its end)" % (hits[0],
                    "no x87 instruction" if not x else "x87 instructions: " + "; ".join(x[:8]), len(seen)))
                if dropped:
                    print("  FAIL: nox87 could not inspect everything: " + "; ".join(dropped[:8]))
                if x or dropped:
                    ok = False
                continue
            if want == "tailjmp":
                hits = [k for k in syms if k == sym or k == "_" + sym]
                if not hits:
                    print("FAIL: symbol not found", sym)
                    ok = False
                    continue
                r = exit_of(pdbg, syms[hits[0]])
                good = r is not None and r.startswith("jmp dword ptr [0x") and r.endswith("]")
                print("  %s leaves with: %s (want an indirect jmp through a stored address)" % (hits[0], r))
                if not good:
                    ok = False
                continue
            if want == "thiscall":
                # 0.2.0-preview6 misc group: a C wrapper around one ReShade API virtual call must load 'this' into ecx and call
                # through the vtable without pushing the object (MSVC and g++ both use __thiscall for member functions)
                hits = [k for k in syms if k == sym or k == "_" + sym]
                if not hits:
                    print("FAIL: symbol not found", sym)
                    ok = False
                    continue
                r = thiscall_shape(pdbg, syms[hits[0]])
                print("  %s: %s" % (hits[0], r))
                if not r.startswith("thiscall ok"):
                    ok = False
                continue
            hits = [k for k in syms if k == sym or k == "_" + sym or k.startswith("@" + sym + "@") or k.startswith(sym + "(") or ("_ZL%d%s" % (len(sym), sym)) in k
                    or k.startswith("@_Z%d%s" % (len(sym), sym))]  # 0.2.0-preview7 (MIN-7): a __fastcall hook another unit refers to is no longer static
            if not hits:
                print("FAIL: symbol not found", sym)
                ok = False
                continue
            r = rets_of(pdbg, syms[hits[0]])
            print("  %s returns with: %s (want %s)" % (hits[0], r, want))
            if r != want:
                ok = False
    print("ALL CHECKS PASSED" if ok else "SOME CHECKS FAILED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
