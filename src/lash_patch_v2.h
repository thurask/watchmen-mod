// lash_patch_v2.h - eyelash UV fix for the generic female heads (Watchmen Part 2 PC, KapowMultiDEDRM.exe).
// Drop-in replacement for lash_patch.h (0.2.0-preview7: docs/reference/lash_patch_v1.h, not compiled) (same namespace, names, functions and hook; only the two restored tables,
// their sha1 comments and kFnvNewA / kFnvNewB differ). Include ONE of the two headers, not both.
//
// WHAT: the "EyeBlow" submesh of four head models stores its 72 UVs in a fully transparent corner of the generic
// EyeBlow.bmp (u 0.0033..0.0620, v 0.3914..0.4609), so the game draws no lashes on them. v1 (lash_patch.h) moved
// each 18-vertex strip with one uniform scale + shift fitted to TwilightLady_Head. v2 writes Twilight Lady's EXACT
// stored UVs (her half-float bytes) into every lash vertex instead.
//
// WHY THIS IS EXACT (measured, 2026-10-10):
//   * The generic EyeBlow.bmp (art/characters/common/textures/head/female, 128x128 DXT5, full mip chain, 21872 B)
//     is byte for byte mips 2..9 of Twilight Lady's EyeBlow.bmp (art/characters/twilightlady/textures, 512x512
//     DXT5, 349552 B): the same painting in the same UV space, at a quarter of her resolution. RGB is 0 (black) in
//     every texel of both; the lash painting is in the alpha only (alpha > 0 only in u 0.023..0.977, v 0.209..0.789).
//   * Lower strips: under the vertex match below, all 20 generic triangles are her 20 triangles with the same
//     winding, so her UVs are the intended mapping. v1's fit was off by up to 4.88 texels of 128
//     (mean 1.34).
//   * Upper strips: her strip has 30 vertices / 40 triangles, ours 18 / 20; each of our 18 vertices matches one of
//     her 30 (v1 residual max 0.68, mean 0.14 texel of 128); with v2 our upper strips cover exactly her
//     UV area (3361 texels of the 128 sheet for v2 and for her: measured), so her 12 extra vertices lie inside
//     the outline of the 18 (inferred). The 3D shape of our strip is coarser than hers (20 vs 40 triangles).
//
// HOW THESE TABLES WERE MADE (scratchpad re/s17/lash_tools/build_v2.py + write_header.py; numpy, toolkit tk180):
//   1. Girl_Head_White.model(.stream) and TwilightLady_Head.model(.stream) from the PC Part 2 extraction
//      (re/s2/s2a/data/pc_p2/extracted): parse_model_header + model_stream_layout; the format-6 stride-56
//      buffers of 72 (Girl) and 96 (Twilight Lady) vertices; 4 bytes at vertex*56+24 (TEXCOORD0, half2).
//      Girl's 288 bytes == kLashOrigA (asserted). Triangles from the tk180 OBJ export of both heads (vertex
//      order == VB order, UVs equal to the VB values within 1e-6, asserted).
//   2. Split each lash submesh into its 4 connected strips (Girl: 18/18/18/18 vertices, Twilight Lady:
//      30/18/30/18; order upper, lower, upper, lower in both). Match each generic vertex to its nearest
//      Twilight Lady vertex in UV after the v1 transform (a bijection in every strip; checked above).
//   3. kLashNewA[i] = Twilight Lady's 4 UV bytes of the matched vertex (copied, no float conversion).
//      kLashNewB: B holds the same stored values in another order; each B vertex takes the A' value of the
//      A vertex with the same stored bytes in the same strip kind (unique and consistent: asserted; the same
//      rule reproduces v1's kLashNewB from v1's kLashNewA exactly).
//   4. Change from v1: max 4.88, mean 0.46 texels of 128 (u, v). New range u -0.0022..1.0449, v 0.1963..0.7793
//      (Twilight Lady's own; texels sampled at u > 1 or u < 0 with a wrapping sampler have alpha 0: measured).
//   Painted texels (alpha >= 95, 128 sheet) inside the lash triangles: v1 95.5 %, v2 88.0 %, Twilight Lady 88.0 %.
//   Orig tables A / B and their uniqueness in game.naz: unchanged from v1 (copied), see 'UNIQUENESS' below.
//   lash_is_restored() of the toolkit (uniform per-strip transform) does NOT recognise the v2 layout.
//
// WHAT V2 DOES NOT FIX (measured from data, render rules read from code; see the task report): the hard, heavy
// look comes from the generic sheet, not from the UVs. Generic EyeBlow sheet: renderType 0 (opaque list,
// alpha TEST ALPHAREF 95 GREATEREQUAL, no blending), twoSided 0, 128x128. Twilight Lady's sheet: renderType 1
// ("Standard with blending": sorted soft-alpha pass, SRCALPHA/INVSRCALPHA), alphaThreshold 13, twoSided 1,
// 512x512. TextureSheet fields (code): renderType int +0x60 (read per frame by the list builder 0x5739d0),
// alphaThreshold byte +0xA0 (ALPHAREF per draw, 0x5696a7), twoSided byte +0xA4, texture +0x64,
// uniqueID +0x48/+0x4C (skin-check work); generic EyeBlow sheet uniqueID 0x494BB5A079BC012A (data).
//
// UNIQUENESS (from v1, measured 2026-10-09): every modelRes in the 7 block pairs + 3 stand-alone modelres files of the user's
//      smoketest/game.naz (677 models, 2668 vertex buffers, 370 of stride 56) was parsed on the PC with the
//      installed toolkit 1.4.0. Exactly five buffers are 72 vertices x stride 56, all format 6, LOD 0, render:
//        bordello : FemaleHead_White1 EyeBlow01 (A), Girl_Head_White EyeBlow02 (A), FimaleGimpMask EyeBlow02 (A),
//                   FemaleHead_White1_Gimp "HeadWhite01" (3rd submesh, EyeBlow sheet) (B)
//        nightclub: FemaleHead_White1 EyeBlow01 (A)
//      A raw byte search of every decompressed asset stream for the four 288-byte patterns at stride 56
//      found these five hits and nothing else (no partial 3-vertex hits, A'/B' found nowhere).
//      The user's naz_repack/_d3e_test.naz (Dominatrix_3 build) gives the same five hits.
//   Orig A and B hold the same 72 UV values in a different vertex order (51 of 72 positions differ).
//
//
// USE (see s11/spec_lash.md): hook VertexBuffer_Dx9 vtable slot 1 (entry 0x009ED248 -> 0x00454216).
// After the original returns, for a buffer with stride 56, 72 vertices, format 6: compare the 72 UV words
// of the system copy staging[1] against kLashOrigA / kLashOrigB; on an exact match write kLashNewA / kLashNewB
// into staging[1] and, if non-null, into the locked VB staging[0] (write-only memory: never read it).
#pragma once
#include <stdint.h>
#include <string.h>

namespace lash {

// --- engine facts (read from code unless marked) -------------------------------------------------------------
constexpr uintptr_t kVbReadStreamSlot = 0x009ED248;  // VertexBuffer_Dx9 vtable 0x009ED244, slot 1 (only reference in the image: measured)
constexpr uintptr_t kVbReadStream     = 0x00454216;  // void __thiscall(VertexBuffer_Dx9*, Stream*, uint32_t staging[2]); ret 8
constexpr uint8_t   kVbReadStreamSig[16] = { 0x53,0x56,0x57,0x8B,0xF1,0xFF,0x76,0x0C,0x8B,0x7E,0x08,0xBB,0xFF,0xFF,0x00,0x00 };
constexpr uint32_t  kVb_Stride  = 0x08;  // uint16 stride (= stride table 0xC791B0[format], set by ctor 0x45776A)
constexpr uint32_t  kVb_Count   = 0x24;  // uint32 vertex count
constexpr uint32_t  kVb_Format  = 0x28;  // uint32 vertex format index (6 = skinned render mesh, decl 0x9ECBE0)
constexpr uint32_t  kVb_Magic   = 0x30;  // uint32 0x12345678 (ctor 0x45776A)
constexpr uint32_t  kVbMagic    = 0x12345678;
constexpr uint32_t  kLashStride = 56, kLashVerts = 72, kLashFormat = 6, kLashUvOffset = 24;

// A: stored UVs of FemaleHead_White1 (EyeBlow01), Girl_Head_White (EyeBlow02), FimaleGimpMask (EyeBlow02)
// sha1 aa6787c6b211f2aab0d442843af4915cdb321e68 (of the 288 bytes)
static const uint8_t kLashOrigA[kLashVerts][4] = {
  {0x14,0x24,0x63,0x36}, /*  0  u 0.015930  v 0.399170 */
  {0x47,0x26,0x74,0x36}, /*  1  u 0.024521  v 0.403320 */
  {0xDD,0x22,0x88,0x36}, /*  2  u 0.013405  v 0.408203 */
  {0x50,0x25,0x93,0x36}, /*  3  u 0.020752  v 0.410889 */
  {0x58,0x1F,0x83,0x36}, /*  4  u 0.007172  v 0.406982 */
  {0xC1,0x24,0x4B,0x36}, /*  5  u 0.018570  v 0.393311 */
  {0x2E,0x27,0x5C,0x36}, /*  6  u 0.028046  v 0.397461 */
  {0x39,0x20,0x5D,0x36}, /*  7  u 0.008247  v 0.397705 */
  {0x05,0x29,0x88,0x36}, /*  8  u 0.039215  v 0.408203 */
  {0x19,0x28,0x9D,0x36}, /*  9  u 0.032013  v 0.413330 */
  {0x04,0x27,0xAD,0x36}, /* 10  u 0.027405  v 0.417236 */
  {0xD9,0x29,0xCC,0x36}, /* 11  u 0.045685  v 0.424805 */
  {0xD8,0x28,0xCF,0x36}, /* 12  u 0.037842  v 0.425537 */
  {0x1C,0x28,0xD0,0x36}, /* 13  u 0.032104  v 0.425781 */
  {0x38,0x2A,0x0E,0x37}, /* 14  u 0.048584  v 0.440918 */
  {0x35,0x29,0x0E,0x37}, /* 15  u 0.040680  v 0.440918 */
  {0x1D,0x28,0x0E,0x37}, /* 16  u 0.032135  v 0.440918 */
  {0xA9,0x20,0x43,0x36}, /* 17  u 0.009102  v 0.391357 */
  {0x48,0x28,0x47,0x37}, /* 18  u 0.033447  v 0.454834 */
  {0x19,0x26,0x40,0x37}, /* 19  u 0.023819  v 0.453125 */
  {0x2A,0x28,0x29,0x37}, /* 20  u 0.032532  v 0.447510 */
  {0x7D,0x26,0x23,0x37}, /* 21  u 0.025345  v 0.446045 */
  {0xE4,0x29,0x22,0x37}, /* 22  u 0.046021  v 0.445801 */
  {0x68,0x28,0x60,0x37}, /* 23  u 0.034424  v 0.460938 */
  {0xD4,0x25,0x5B,0x37}, /* 24  u 0.022766  v 0.459717 */
  {0x4F,0x2A,0x36,0x37}, /* 25  u 0.049286  v 0.450684 */
  {0x6C,0x22,0x53,0x37}, /* 26  u 0.012543  v 0.457764 */
  {0x0A,0x24,0x36,0x37}, /* 27  u 0.015778  v 0.450684 */
  {0xFC,0x24,0x15,0x37}, /* 28  u 0.019470  v 0.442627 */
  {0xC7,0x1A,0x40,0x37}, /* 29  u 0.003309  v 0.453125 */
  {0xF8,0x1F,0x23,0x37}, /* 30  u 0.007782  v 0.446045 */
  {0x6D,0x23,0x04,0x37}, /* 31  u 0.014503  v 0.438477 */
  {0xAF,0x2B,0x12,0x37}, /* 32  u 0.060028  v 0.441895 */
  {0xB3,0x2A,0x49,0x37}, /* 33  u 0.052338  v 0.455322 */
  {0x46,0x2B,0xFF,0x36}, /* 34  u 0.056824  v 0.437256 */
  {0xEE,0x2B,0x27,0x37}, /* 35  u 0.061951  v 0.447021 */
  {0x14,0x24,0x63,0x36}, /* 36  u 0.015930  v 0.399170 */
  {0xC1,0x24,0x4B,0x36}, /* 37  u 0.018570  v 0.393311 */
  {0x39,0x20,0x5D,0x36}, /* 38  u 0.008247  v 0.397705 */
  {0xA9,0x20,0x43,0x36}, /* 39  u 0.009102  v 0.391357 */
  {0x58,0x1F,0x83,0x36}, /* 40  u 0.007172  v 0.406982 */
  {0x47,0x26,0x74,0x36}, /* 41  u 0.024521  v 0.403320 */
  {0x2E,0x27,0x5C,0x36}, /* 42  u 0.028046  v 0.397461 */
  {0xDD,0x22,0x88,0x36}, /* 43  u 0.013405  v 0.408203 */
  {0x19,0x28,0x9D,0x36}, /* 44  u 0.032013  v 0.413330 */
  {0x05,0x29,0x88,0x36}, /* 45  u 0.039215  v 0.408203 */
  {0x50,0x25,0x93,0x36}, /* 46  u 0.020752  v 0.410889 */
  {0xD8,0x28,0xCF,0x36}, /* 47  u 0.037842  v 0.425537 */
  {0xD9,0x29,0xCC,0x36}, /* 48  u 0.045685  v 0.424805 */
  {0x04,0x27,0xAD,0x36}, /* 49  u 0.027405  v 0.417236 */
  {0x35,0x29,0x0E,0x37}, /* 50  u 0.040680  v 0.440918 */
  {0x38,0x2A,0x0E,0x37}, /* 51  u 0.048584  v 0.440918 */
  {0x1C,0x28,0xD0,0x36}, /* 52  u 0.032104  v 0.425781 */
  {0x1D,0x28,0x0E,0x37}, /* 53  u 0.032135  v 0.440918 */
  {0x4F,0x2A,0x36,0x37}, /* 54  u 0.049286  v 0.450684 */
  {0xB3,0x2A,0x49,0x37}, /* 55  u 0.052338  v 0.455322 */
  {0xAF,0x2B,0x12,0x37}, /* 56  u 0.060028  v 0.441895 */
  {0x48,0x28,0x47,0x37}, /* 57  u 0.033447  v 0.454834 */
  {0x68,0x28,0x60,0x37}, /* 58  u 0.034424  v 0.460938 */
  {0xE4,0x29,0x22,0x37}, /* 59  u 0.046021  v 0.445801 */
  {0x46,0x2B,0xFF,0x36}, /* 60  u 0.056824  v 0.437256 */
  {0xEE,0x2B,0x27,0x37}, /* 61  u 0.061951  v 0.447021 */
  {0x2A,0x28,0x29,0x37}, /* 62  u 0.032532  v 0.447510 */
  {0x19,0x26,0x40,0x37}, /* 63  u 0.023819  v 0.453125 */
  {0xD4,0x25,0x5B,0x37}, /* 64  u 0.022766  v 0.459717 */
  {0x7D,0x26,0x23,0x37}, /* 65  u 0.025345  v 0.446045 */
  {0x0A,0x24,0x36,0x37}, /* 66  u 0.015778  v 0.450684 */
  {0x6C,0x22,0x53,0x37}, /* 67  u 0.012543  v 0.457764 */
  {0xFC,0x24,0x15,0x37}, /* 68  u 0.019470  v 0.442627 */
  {0xF8,0x1F,0x23,0x37}, /* 69  u 0.007782  v 0.446045 */
  {0xC7,0x1A,0x40,0x37}, /* 70  u 0.003309  v 0.453125 */
  {0x6D,0x23,0x04,0x37}, /* 71  u 0.014503  v 0.438477 */
};

// A': Twilight Lady's own lash UVs, in table A's vertex order
// sha1 e94899a01e41f22586fbb2f109581049208eb453 (of the 288 bytes)
static const uint8_t kLashNewA[kLashVerts][4] = {
  {0x4A,0x39,0x9C,0x34}, /*  0  u 0.661133  v 0.288086 */
  {0x19,0x3A,0x67,0x35}, /*  1  u 0.762207  v 0.337646 */
  {0x0D,0x39,0x49,0x36}, /*  2  u 0.631348  v 0.392822 */
  {0xBE,0x39,0xCD,0x36}, /*  3  u 0.717773  v 0.425049 */
  {0x76,0x38,0xFB,0x35}, /*  4  u 0.557617  v 0.373779 */
  {0x8A,0x39,0xF3,0x32}, /*  5  u 0.692383  v 0.217163 */
  {0x6E,0x3A,0x4D,0x34}, /*  6  u 0.803711  v 0.268799 */
  {0x91,0x38,0x4E,0x34}, /*  7  u 0.570801  v 0.269043 */
  {0x7C,0x3B,0x51,0x36}, /*  8  u 0.935547  v 0.394775 */
  {0xCE,0x3A,0x44,0x37}, /*  9  u 0.850586  v 0.454102 */
  {0x5F,0x3A,0x01,0x38}, /* 10  u 0.796387  v 0.500488 */
  {0x0B,0x3C,0xB7,0x38}, /* 11  u 1.010742  v 0.589355 */
  {0x5A,0x3B,0xC8,0x38}, /* 12  u 0.918945  v 0.597656 */
  {0xD0,0x3A,0xCC,0x38}, /* 13  u 0.851562  v 0.599609 */
  {0x2E,0x3C,0x3A,0x3A}, /* 14  u 1.044922  v 0.778320 */
  {0x9F,0x3B,0x3B,0x3A}, /* 15  u 0.952637  v 0.778809 */
  {0xD1,0x3A,0x3C,0x3A}, /* 16  u 0.852051  v 0.779297 */
  {0xA6,0x38,0x48,0x32}, /* 17  u 0.581055  v 0.196289 */
  {0x8F,0x35,0x4F,0x39}, /* 18  u 0.347412  v 0.663574 */
  {0x8B,0x33,0x29,0x39}, /* 19  u 0.235718  v 0.645020 */
  {0x78,0x35,0xD2,0x38}, /* 20  u 0.341797  v 0.602539 */
  {0x18,0x34,0xAA,0x38}, /* 21  u 0.255859  v 0.583008 */
  {0x0E,0x38,0x95,0x38}, /* 22  u 0.506836  v 0.572754 */
  {0xBE,0x35,0xE1,0x39}, /* 23  u 0.358887  v 0.734863 */
  {0x27,0x33,0xC3,0x39}, /* 24  u 0.223511  v 0.720215 */
  {0x3F,0x38,0xE9,0x38}, /* 25  u 0.530762  v 0.613770 */
  {0xB6,0x2E,0x95,0x39}, /* 26  u 0.104858  v 0.697754 */
  {0x8E,0x30,0xEF,0x38}, /* 27  u 0.142334  v 0.616699 */
  {0xC4,0x31,0x55,0x38}, /* 28  u 0.180176  v 0.541504 */
  {0x70,0x98,0xDE,0x38}, /* 29  u -0.002167  v 0.608398 */
  {0x56,0x2C,0x63,0x38}, /* 30  u 0.067749  v 0.548340 */
  {0xF1,0x2F,0xC8,0x37}, /* 31  u 0.124084  v 0.486328 */
  {0x3E,0x39,0x19,0x38}, /* 32  u 0.655273  v 0.512207 */
  {0x87,0x38,0x59,0x39}, /* 33  u 0.565918  v 0.668457 */
  {0x02,0x39,0x7B,0x37}, /* 34  u 0.625977  v 0.467529 */
  {0x6C,0x39,0x97,0x38}, /* 35  u 0.677734  v 0.573730 */
  {0x4A,0x39,0x9C,0x34}, /* 36  u 0.661133  v 0.288086 */
  {0x8A,0x39,0xF3,0x32}, /* 37  u 0.692383  v 0.217163 */
  {0x91,0x38,0x4E,0x34}, /* 38  u 0.570801  v 0.269043 */
  {0xA6,0x38,0x48,0x32}, /* 39  u 0.581055  v 0.196289 */
  {0x76,0x38,0xFB,0x35}, /* 40  u 0.557617  v 0.373779 */
  {0x19,0x3A,0x67,0x35}, /* 41  u 0.762207  v 0.337646 */
  {0x6E,0x3A,0x4D,0x34}, /* 42  u 0.803711  v 0.268799 */
  {0x0D,0x39,0x49,0x36}, /* 43  u 0.631348  v 0.392822 */
  {0xCE,0x3A,0x44,0x37}, /* 44  u 0.850586  v 0.454102 */
  {0x7C,0x3B,0x51,0x36}, /* 45  u 0.935547  v 0.394775 */
  {0xBE,0x39,0xCD,0x36}, /* 46  u 0.717773  v 0.425049 */
  {0x5A,0x3B,0xC8,0x38}, /* 47  u 0.918945  v 0.597656 */
  {0x0B,0x3C,0xB7,0x38}, /* 48  u 1.010742  v 0.589355 */
  {0x5F,0x3A,0x01,0x38}, /* 49  u 0.796387  v 0.500488 */
  {0x9F,0x3B,0x3B,0x3A}, /* 50  u 0.952637  v 0.778809 */
  {0x2E,0x3C,0x3A,0x3A}, /* 51  u 1.044922  v 0.778320 */
  {0xD0,0x3A,0xCC,0x38}, /* 52  u 0.851562  v 0.599609 */
  {0xD1,0x3A,0x3C,0x3A}, /* 53  u 0.852051  v 0.779297 */
  {0x3F,0x38,0xE9,0x38}, /* 54  u 0.530762  v 0.613770 */
  {0x87,0x38,0x59,0x39}, /* 55  u 0.565918  v 0.668457 */
  {0x3E,0x39,0x19,0x38}, /* 56  u 0.655273  v 0.512207 */
  {0x8F,0x35,0x4F,0x39}, /* 57  u 0.347412  v 0.663574 */
  {0xBE,0x35,0xE1,0x39}, /* 58  u 0.358887  v 0.734863 */
  {0x0E,0x38,0x95,0x38}, /* 59  u 0.506836  v 0.572754 */
  {0x02,0x39,0x7B,0x37}, /* 60  u 0.625977  v 0.467529 */
  {0x6C,0x39,0x97,0x38}, /* 61  u 0.677734  v 0.573730 */
  {0x78,0x35,0xD2,0x38}, /* 62  u 0.341797  v 0.602539 */
  {0x8B,0x33,0x29,0x39}, /* 63  u 0.235718  v 0.645020 */
  {0x27,0x33,0xC3,0x39}, /* 64  u 0.223511  v 0.720215 */
  {0x18,0x34,0xAA,0x38}, /* 65  u 0.255859  v 0.583008 */
  {0x8E,0x30,0xEF,0x38}, /* 66  u 0.142334  v 0.616699 */
  {0xB6,0x2E,0x95,0x39}, /* 67  u 0.104858  v 0.697754 */
  {0xC4,0x31,0x55,0x38}, /* 68  u 0.180176  v 0.541504 */
  {0x56,0x2C,0x63,0x38}, /* 69  u 0.067749  v 0.548340 */
  {0x70,0x98,0xDE,0x38}, /* 70  u -0.002167  v 0.608398 */
  {0xF1,0x2F,0xC8,0x37}, /* 71  u 0.124084  v 0.486328 */
};

// B: stored UVs of FemaleHead_White1_Gimp (72-vertex submesh "HeadWhite01", EyeBlow sheet)
// sha1 421044304280d1daad9aae30d441104351627370 (of the 288 bytes)
static const uint8_t kLashOrigB[kLashVerts][4] = {
  {0x14,0x24,0x63,0x36}, /*  0  u 0.015930  v 0.399170 */
  {0xDD,0x22,0x88,0x36}, /*  1  u 0.013405  v 0.408203 */
  {0x58,0x1F,0x83,0x36}, /*  2  u 0.007172  v 0.406982 */
  {0x39,0x20,0x5D,0x36}, /*  3  u 0.008247  v 0.397705 */
  {0x2E,0x27,0x5C,0x36}, /*  4  u 0.028046  v 0.397461 */
  {0x47,0x26,0x74,0x36}, /*  5  u 0.024521  v 0.403320 */
  {0xC1,0x24,0x4B,0x36}, /*  6  u 0.018570  v 0.393311 */
  {0x50,0x25,0x93,0x36}, /*  7  u 0.020752  v 0.410889 */
  {0x05,0x29,0x88,0x36}, /*  8  u 0.039215  v 0.408203 */
  {0x19,0x28,0x9D,0x36}, /*  9  u 0.032013  v 0.413330 */
  {0x04,0x27,0xAD,0x36}, /* 10  u 0.027405  v 0.417236 */
  {0xD9,0x29,0xCC,0x36}, /* 11  u 0.045685  v 0.424805 */
  {0xD8,0x28,0xCF,0x36}, /* 12  u 0.037842  v 0.425537 */
  {0x1C,0x28,0xD0,0x36}, /* 13  u 0.032104  v 0.425781 */
  {0x38,0x2A,0x0E,0x37}, /* 14  u 0.048584  v 0.440918 */
  {0x35,0x29,0x0E,0x37}, /* 15  u 0.040680  v 0.440918 */
  {0x1D,0x28,0x0E,0x37}, /* 16  u 0.032135  v 0.440918 */
  {0xA9,0x20,0x43,0x36}, /* 17  u 0.009102  v 0.391357 */
  {0x4F,0x2A,0x36,0x37}, /* 18  u 0.049286  v 0.450684 */
  {0xE4,0x29,0x22,0x37}, /* 19  u 0.046021  v 0.445801 */
  {0x46,0x2B,0xFF,0x36}, /* 20  u 0.056824  v 0.437256 */
  {0x48,0x28,0x47,0x37}, /* 21  u 0.033447  v 0.454834 */
  {0x2A,0x28,0x29,0x37}, /* 22  u 0.032532  v 0.447510 */
  {0xB3,0x2A,0x49,0x37}, /* 23  u 0.052338  v 0.455322 */
  {0xAF,0x2B,0x12,0x37}, /* 24  u 0.060028  v 0.441895 */
  {0x68,0x28,0x60,0x37}, /* 25  u 0.034424  v 0.460938 */
  {0xD4,0x25,0x5B,0x37}, /* 26  u 0.022766  v 0.459717 */
  {0x19,0x26,0x40,0x37}, /* 27  u 0.023819  v 0.453125 */
  {0x7D,0x26,0x23,0x37}, /* 28  u 0.025345  v 0.446045 */
  {0x6C,0x22,0x53,0x37}, /* 29  u 0.012543  v 0.457764 */
  {0x0A,0x24,0x36,0x37}, /* 30  u 0.015778  v 0.450684 */
  {0xFC,0x24,0x15,0x37}, /* 31  u 0.019470  v 0.442627 */
  {0xC7,0x1A,0x40,0x37}, /* 32  u 0.003309  v 0.453125 */
  {0xF8,0x1F,0x23,0x37}, /* 33  u 0.007782  v 0.446045 */
  {0x6D,0x23,0x04,0x37}, /* 34  u 0.014503  v 0.438477 */
  {0xEE,0x2B,0x27,0x37}, /* 35  u 0.061951  v 0.447021 */
  {0x14,0x24,0x63,0x36}, /* 36  u 0.015930  v 0.399170 */
  {0x39,0x20,0x5D,0x36}, /* 37  u 0.008247  v 0.397705 */
  {0x58,0x1F,0x83,0x36}, /* 38  u 0.007172  v 0.406982 */
  {0xDD,0x22,0x88,0x36}, /* 39  u 0.013405  v 0.408203 */
  {0x2E,0x27,0x5C,0x36}, /* 40  u 0.028046  v 0.397461 */
  {0xC1,0x24,0x4B,0x36}, /* 41  u 0.018570  v 0.393311 */
  {0x47,0x26,0x74,0x36}, /* 42  u 0.024521  v 0.403320 */
  {0xA9,0x20,0x43,0x36}, /* 43  u 0.009102  v 0.391357 */
  {0x05,0x29,0x88,0x36}, /* 44  u 0.039215  v 0.408203 */
  {0x19,0x28,0x9D,0x36}, /* 45  u 0.032013  v 0.413330 */
  {0x50,0x25,0x93,0x36}, /* 46  u 0.020752  v 0.410889 */
  {0xD9,0x29,0xCC,0x36}, /* 47  u 0.045685  v 0.424805 */
  {0xD8,0x28,0xCF,0x36}, /* 48  u 0.037842  v 0.425537 */
  {0x04,0x27,0xAD,0x36}, /* 49  u 0.027405  v 0.417236 */
  {0x38,0x2A,0x0E,0x37}, /* 50  u 0.048584  v 0.440918 */
  {0x35,0x29,0x0E,0x37}, /* 51  u 0.040680  v 0.440918 */
  {0x1C,0x28,0xD0,0x36}, /* 52  u 0.032104  v 0.425781 */
  {0x1D,0x28,0x0E,0x37}, /* 53  u 0.032135  v 0.440918 */
  {0x46,0x2B,0xFF,0x36}, /* 54  u 0.056824  v 0.437256 */
  {0xE4,0x29,0x22,0x37}, /* 55  u 0.046021  v 0.445801 */
  {0x4F,0x2A,0x36,0x37}, /* 56  u 0.049286  v 0.450684 */
  {0x48,0x28,0x47,0x37}, /* 57  u 0.033447  v 0.454834 */
  {0x2A,0x28,0x29,0x37}, /* 58  u 0.032532  v 0.447510 */
  {0xAF,0x2B,0x12,0x37}, /* 59  u 0.060028  v 0.441895 */
  {0xB3,0x2A,0x49,0x37}, /* 60  u 0.052338  v 0.455322 */
  {0x68,0x28,0x60,0x37}, /* 61  u 0.034424  v 0.460938 */
  {0xD4,0x25,0x5B,0x37}, /* 62  u 0.022766  v 0.459717 */
  {0x19,0x26,0x40,0x37}, /* 63  u 0.023819  v 0.453125 */
  {0x7D,0x26,0x23,0x37}, /* 64  u 0.025345  v 0.446045 */
  {0x6C,0x22,0x53,0x37}, /* 65  u 0.012543  v 0.457764 */
  {0x0A,0x24,0x36,0x37}, /* 66  u 0.015778  v 0.450684 */
  {0xFC,0x24,0x15,0x37}, /* 67  u 0.019470  v 0.442627 */
  {0xC7,0x1A,0x40,0x37}, /* 68  u 0.003309  v 0.453125 */
  {0xF8,0x1F,0x23,0x37}, /* 69  u 0.007782  v 0.446045 */
  {0x6D,0x23,0x04,0x37}, /* 70  u 0.014503  v 0.438477 */
  {0xEE,0x2B,0x27,0x37}, /* 71  u 0.061951  v 0.447021 */
};

// B': Twilight Lady's own lash UVs, in table B's vertex order
// sha1 678024a9662a4e5ae88157ed2c7b3ee2ee4d6a9d (of the 288 bytes)
static const uint8_t kLashNewB[kLashVerts][4] = {
  {0x4A,0x39,0x9C,0x34}, /*  0  u 0.661133  v 0.288086 */
  {0x0D,0x39,0x49,0x36}, /*  1  u 0.631348  v 0.392822 */
  {0x76,0x38,0xFB,0x35}, /*  2  u 0.557617  v 0.373779 */
  {0x91,0x38,0x4E,0x34}, /*  3  u 0.570801  v 0.269043 */
  {0x6E,0x3A,0x4D,0x34}, /*  4  u 0.803711  v 0.268799 */
  {0x19,0x3A,0x67,0x35}, /*  5  u 0.762207  v 0.337646 */
  {0x8A,0x39,0xF3,0x32}, /*  6  u 0.692383  v 0.217163 */
  {0xBE,0x39,0xCD,0x36}, /*  7  u 0.717773  v 0.425049 */
  {0x7C,0x3B,0x51,0x36}, /*  8  u 0.935547  v 0.394775 */
  {0xCE,0x3A,0x44,0x37}, /*  9  u 0.850586  v 0.454102 */
  {0x5F,0x3A,0x01,0x38}, /* 10  u 0.796387  v 0.500488 */
  {0x0B,0x3C,0xB7,0x38}, /* 11  u 1.010742  v 0.589355 */
  {0x5A,0x3B,0xC8,0x38}, /* 12  u 0.918945  v 0.597656 */
  {0xD0,0x3A,0xCC,0x38}, /* 13  u 0.851562  v 0.599609 */
  {0x2E,0x3C,0x3A,0x3A}, /* 14  u 1.044922  v 0.778320 */
  {0x9F,0x3B,0x3B,0x3A}, /* 15  u 0.952637  v 0.778809 */
  {0xD1,0x3A,0x3C,0x3A}, /* 16  u 0.852051  v 0.779297 */
  {0xA6,0x38,0x48,0x32}, /* 17  u 0.581055  v 0.196289 */
  {0x3F,0x38,0xE9,0x38}, /* 18  u 0.530762  v 0.613770 */
  {0x0E,0x38,0x95,0x38}, /* 19  u 0.506836  v 0.572754 */
  {0x02,0x39,0x7B,0x37}, /* 20  u 0.625977  v 0.467529 */
  {0x8F,0x35,0x4F,0x39}, /* 21  u 0.347412  v 0.663574 */
  {0x78,0x35,0xD2,0x38}, /* 22  u 0.341797  v 0.602539 */
  {0x87,0x38,0x59,0x39}, /* 23  u 0.565918  v 0.668457 */
  {0x3E,0x39,0x19,0x38}, /* 24  u 0.655273  v 0.512207 */
  {0xBE,0x35,0xE1,0x39}, /* 25  u 0.358887  v 0.734863 */
  {0x27,0x33,0xC3,0x39}, /* 26  u 0.223511  v 0.720215 */
  {0x8B,0x33,0x29,0x39}, /* 27  u 0.235718  v 0.645020 */
  {0x18,0x34,0xAA,0x38}, /* 28  u 0.255859  v 0.583008 */
  {0xB6,0x2E,0x95,0x39}, /* 29  u 0.104858  v 0.697754 */
  {0x8E,0x30,0xEF,0x38}, /* 30  u 0.142334  v 0.616699 */
  {0xC4,0x31,0x55,0x38}, /* 31  u 0.180176  v 0.541504 */
  {0x70,0x98,0xDE,0x38}, /* 32  u -0.002167  v 0.608398 */
  {0x56,0x2C,0x63,0x38}, /* 33  u 0.067749  v 0.548340 */
  {0xF1,0x2F,0xC8,0x37}, /* 34  u 0.124084  v 0.486328 */
  {0x6C,0x39,0x97,0x38}, /* 35  u 0.677734  v 0.573730 */
  {0x4A,0x39,0x9C,0x34}, /* 36  u 0.661133  v 0.288086 */
  {0x91,0x38,0x4E,0x34}, /* 37  u 0.570801  v 0.269043 */
  {0x76,0x38,0xFB,0x35}, /* 38  u 0.557617  v 0.373779 */
  {0x0D,0x39,0x49,0x36}, /* 39  u 0.631348  v 0.392822 */
  {0x6E,0x3A,0x4D,0x34}, /* 40  u 0.803711  v 0.268799 */
  {0x8A,0x39,0xF3,0x32}, /* 41  u 0.692383  v 0.217163 */
  {0x19,0x3A,0x67,0x35}, /* 42  u 0.762207  v 0.337646 */
  {0xA6,0x38,0x48,0x32}, /* 43  u 0.581055  v 0.196289 */
  {0x7C,0x3B,0x51,0x36}, /* 44  u 0.935547  v 0.394775 */
  {0xCE,0x3A,0x44,0x37}, /* 45  u 0.850586  v 0.454102 */
  {0xBE,0x39,0xCD,0x36}, /* 46  u 0.717773  v 0.425049 */
  {0x0B,0x3C,0xB7,0x38}, /* 47  u 1.010742  v 0.589355 */
  {0x5A,0x3B,0xC8,0x38}, /* 48  u 0.918945  v 0.597656 */
  {0x5F,0x3A,0x01,0x38}, /* 49  u 0.796387  v 0.500488 */
  {0x2E,0x3C,0x3A,0x3A}, /* 50  u 1.044922  v 0.778320 */
  {0x9F,0x3B,0x3B,0x3A}, /* 51  u 0.952637  v 0.778809 */
  {0xD0,0x3A,0xCC,0x38}, /* 52  u 0.851562  v 0.599609 */
  {0xD1,0x3A,0x3C,0x3A}, /* 53  u 0.852051  v 0.779297 */
  {0x02,0x39,0x7B,0x37}, /* 54  u 0.625977  v 0.467529 */
  {0x0E,0x38,0x95,0x38}, /* 55  u 0.506836  v 0.572754 */
  {0x3F,0x38,0xE9,0x38}, /* 56  u 0.530762  v 0.613770 */
  {0x8F,0x35,0x4F,0x39}, /* 57  u 0.347412  v 0.663574 */
  {0x78,0x35,0xD2,0x38}, /* 58  u 0.341797  v 0.602539 */
  {0x3E,0x39,0x19,0x38}, /* 59  u 0.655273  v 0.512207 */
  {0x87,0x38,0x59,0x39}, /* 60  u 0.565918  v 0.668457 */
  {0xBE,0x35,0xE1,0x39}, /* 61  u 0.358887  v 0.734863 */
  {0x27,0x33,0xC3,0x39}, /* 62  u 0.223511  v 0.720215 */
  {0x8B,0x33,0x29,0x39}, /* 63  u 0.235718  v 0.645020 */
  {0x18,0x34,0xAA,0x38}, /* 64  u 0.255859  v 0.583008 */
  {0xB6,0x2E,0x95,0x39}, /* 65  u 0.104858  v 0.697754 */
  {0x8E,0x30,0xEF,0x38}, /* 66  u 0.142334  v 0.616699 */
  {0xC4,0x31,0x55,0x38}, /* 67  u 0.180176  v 0.541504 */
  {0x70,0x98,0xDE,0x38}, /* 68  u -0.002167  v 0.608398 */
  {0x56,0x2C,0x63,0x38}, /* 69  u 0.067749  v 0.548340 */
  {0xF1,0x2F,0xC8,0x37}, /* 70  u 0.124084  v 0.486328 */
  {0x6C,0x39,0x97,0x38}, /* 71  u 0.677734  v 0.573730 */
};

// FNV-1a 32 of each 288-byte table (computed offline from the same bytes as the sha1s above). The add-on
// can call tables_ok() once at start-up to catch a damaged/edited header before installing the hook.
constexpr uint32_t kFnvOrigA = 0xDF429489, kFnvNewA = 0x72EB2DF9, kFnvOrigB = 0xECB40951, kFnvNewB = 0xDA54D235;
inline uint32_t fnv1a(const uint8_t (*tab)[4])
{
	uint32_t h = 0x811C9DC5u;
	for (uint32_t i = 0; i < kLashVerts; ++i)
		for (int b = 0; b < 4; ++b)
			h = (h ^ tab[i][b]) * 0x01000193u;
	return h;
}
inline bool tables_ok()
{
	return fnv1a(kLashOrigA) == kFnvOrigA && fnv1a(kLashNewA) == kFnvNewA &&
		fnv1a(kLashOrigB) == kFnvOrigB && fnv1a(kLashNewB) == kFnvNewB;
}

// Result of try_patch: 0 = not ours, 1 = table A patched, 2 = table B patched.
// sys    = staging[1]: the engine's system copy (72*56 bytes + guard), readable and writable.
// locked = staging[0]: the locked DEFAULT-pool VB, write-only (may be null). Never read from it.
// Allocation-free, no engine calls, no locks; safe on any thread.
inline bool uv_equal(const uint8_t *vb, const uint8_t (*tab)[4])
{
	for (uint32_t i = 0; i < kLashVerts; ++i)
		if (memcmp(vb + i * kLashStride + kLashUvOffset, tab[i], 4) != 0)
			return false;
	return true;
}

inline int try_patch(uint8_t *sys, uint8_t *locked)
{
	// NOTE: A and B share their first UV word, so each table is compared in full (no first-word dispatch).
	const uint8_t (*to)[4] = nullptr;
	int which = 0;
	if (uv_equal(sys, kLashOrigA))
		to = kLashNewA, which = 1;
	else if (uv_equal(sys, kLashOrigB))
		to = kLashNewB, which = 2;
	else
		return 0;
	for (uint32_t i = 0; i < kLashVerts; ++i)
	{
		memcpy(sys + i * kLashStride + kLashUvOffset, to[i], 4);
		if (locked)
			memcpy(locked + i * kLashStride + kLashUvOffset, to[i], 4);
	}
	return which;
}

} // namespace lash
