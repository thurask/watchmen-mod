#!/usr/bin/env python3
"""Make the Dominatrix_3 loader fixtures for the offline test (test_host/host.cpp, Wine).

Usage: make_d3_fixtures.py <out_dir> [<dir with the real bordello_d3.block_h_z, .block_s_z, manifest.txt>]

Writes small synthetic block pairs that follow the real header layout (400-byte header, asset table of
records 6 x u32 blob size, u32 type, u32 name length incl. NUL, name, u8 hasStream, 6 x (u32 off, u32 size)),
one folder per case, each with a manifest.txt in the build tool's format (wm-d3-manifest-1):
  d3_valid    passes every check
  d3_badsize  manifest h.size off by one              -> size warning
  d3_nomarker no TwilightLadyHair_D3.model record     -> marker warning
  d3_pair     TOC stream end != stream file size      -> pairing warning
  d3_badsha   valid, but the manifest's h.sha256 is wrong -> SHA-256 check mismatch
  d3_defect   valid, manifest h.sha256 = the v0.1.3 / July build (818a24d3...) -> known-defective warning (v0.1.4)
  d3_real     symlinks to the real files (only when the second argument is given)
"""
import hashlib, os, struct, sys

GUID = b"DB851B2E-F452-47f7-9C7D-0BD4918F6F07"
LAST = b"/Levels/Game_Levels_Part2/Bordello/Bordello.fragment\0"
MARKER = b"/art/characters/twilightlady/models/TwilightLadyHair_D3.model\0"


def record(name, typ, streams=None):
    r = struct.pack("<6I", 10, 0, 0, 0, 0, 0) + struct.pack("<II", typ, len(name)) + name
    if streams is None:
        return r + b"\0"
    r += b"\1"
    for off, size in streams:
        r += struct.pack("<II", off, size)
    return r


def build(marker=True, stream_end_delta=0, s_size=4096):
    recs = [record(b"/art/test/a.texture\0", 0x7D8D9A63, [(2, 1000)] * 6),
            record(b"/art/test/b.model\0", 0xF2E47ACB, [(1002, s_size - 1002 + stream_end_delta)] * 6)]
    if marker:
        recs.append(record(MARKER, 0xF2E47ACB))
    recs.append(record(LAST, 0x12345678))
    tables = b"".join(recs)
    blobs = b"\xAB" * 333
    h_size = 400 + len(tables) + len(blobs) + 8
    hdr = bytearray(400)
    struct.pack_into("<I", hdr, 0x20, 0x79D3E0DA)
    hdr[0x24:0x24 + 36] = GUID
    struct.pack_into("<I", hdr, 0x14C, len(tables))
    struct.pack_into("<I", hdr, 0x158, h_size - 8)
    struct.pack_into("<I", hdr, 0x15C, 8)
    struct.pack_into("<I", hdr, 0x160, len(recs))
    struct.pack_into("<I", hdr, 0x164, 0)
    struct.pack_into("<I", hdr, 0x168, 2)
    h = bytes(hdr) + tables + blobs + b"TRAILER!"
    assert len(h) == h_size
    s = b"\x78\x9C" + bytes(range(256)) * ((s_size - 2) // 256) + b"\0" * ((s_size - 2) % 256)
    assert len(s) == s_size
    return h, s


def manifest(h, s, h_size=None, h_sha=None):
    return ("# test fixture\nformat=wm-d3-manifest-1\nh.file=bordello_d3.block_h_z\nh.size=%d\nh.sha256=%s\n"
            "s.file=bordello_d3.block_s_z\ns.size=%d\ns.sha256=%s\n" % (
                h_size if h_size is not None else len(h), h_sha or hashlib.sha256(h).hexdigest(),
                len(s), hashlib.sha256(s).hexdigest())).encode()


def write(out, name, h, s, man):
    d = os.path.join(out, name)
    os.makedirs(d, exist_ok=True)
    for fn, data in (("bordello_d3.block_h_z", h), ("bordello_d3.block_s_z", s), ("manifest.txt", man)):
        with open(os.path.join(d, fn), "wb") as f:
            f.write(data)


def main():
    out = sys.argv[1]
    h, s = build()
    write(out, "d3_valid", h, s, manifest(h, s))
    # 0.2.0-preview23: valid, and the manifest advertises the cage-dance states (variant test 5 data)
    write(out, "d3_dances", h, s, manifest(h, s) + b"dance_states=64,65,66\nfidget_states=90-115\n")
    write(out, "d3_badsize", h, s, manifest(h, s, h_size=len(h) + 1))
    hn, sn = build(marker=False)
    write(out, "d3_nomarker", hn, sn, manifest(hn, sn))
    hp, sp = build(stream_end_delta=-10)
    write(out, "d3_pair", hp, sp, manifest(hp, sp))
    write(out, "d3_badsha", h, s, manifest(h, s, h_sha="0" * 64))
    # v0.1.4: valid files whose manifest names the v0.1.3 / July build (known to cut Dominatrix_5's skin settings)
    write(out, "d3_defect", h, s, manifest(h, s, h_sha="818a24d34202c39c223b9dbd9fbc1fc02f83653b0df195e3fee5d42aea686968"))
    if len(sys.argv) > 2:
        d = os.path.join(out, "d3_real")
        os.makedirs(d, exist_ok=True)
        for fn in ("bordello_d3.block_h_z", "bordello_d3.block_s_z", "manifest.txt"):
            dst = os.path.join(d, fn)
            if os.path.lexists(dst):
                os.remove(dst)
            os.symlink(os.path.abspath(os.path.join(sys.argv[2], fn)), dst)
    print("fixtures written to", out)


if __name__ == "__main__":
    main()
