#!/usr/bin/env python3
"""Write the test host's synthetic fixtures into <out dir>.

Usage: gen_fixtures.py <out dir> [--fragments]

Always written (no game or personal files involved):
  PROGRESS.kpw            a Part 2 profile that finished the three levels in every save type, all six pickups per hero
  SETTINGS.kpw            default options and the default control map; player 2 on a generic pad
  PROGRESS_edited_py.kpw  PROGRESS.kpw after the reference edit of profile_test.cpp, encoded here independently of
                          the add-on's C++ writer (src/kpw.h), so the test compares two encoders
  ReShade_sample.log      a ReShade 6.8.0 log: one session, 32 effects compiled, 2 warnings
  ReShade_sample.ini      a ReShade.ini with the keys the self-test reads
With --fragments also:
  enemies.fragment, sound.fragment
                          stand-ins for the Bordello Enemies.fragment and Sound.fragment: the container layout the add-on
                          checks (stream length and chunk count) and the 70 + 3 values its patch tables compare, zeros
                          elsewhere. They test the hook's logic only; whether the tables match the game's files needs the
                          real fragments (run_tests.sh arguments).

KPWF layout (src/kpw.h): u32 5, "KPWF\\0", u32 2, u32 nChars, UTF-16LE title incl. NUL, u32 payloadBytes, then records
[u32 entity][u32 key hash][u32 type hash][u32 nWords][words]. Lists are a count followed by the items; a string is its word
count followed by its bytes incl. NUL, zero-padded to 4.
"""
import os
import re
import struct
import sys


def name_hash(s):
    """bit-serial CRC, poly 0x04C11DB7, init 0, data bits LSB first, each byte ANDed with 0xDF (src/kpw.h name_hash)"""
    crc = 0
    for ch in s.encode('ascii'):
        b = ch & 0xDF
        for bit in range(8):
            neg = crc & 0x80000000
            crc = ((crc << 1) & 0xFFFFFFFF) | ((b >> bit) & 1)
            if neg:
                crc ^= 0x04C11DB7
    return crc


LPS_ID, SETTINGS_ID = 0x9B677B3B, 0x163975AE


def u32(v):
    return v & 0xFFFFFFFF


def f32(v):
    return struct.unpack('<I', struct.pack('<f', v))[0]


def enc(value, depth, base):
    if depth > 0:
        out = [len(value)]
        for item in value:
            out += enc(item, depth - 1, base)
        return out
    if base == 'truth':
        return [1 if value else 0]
    if base == 'integer':
        return [u32(value)]
    if base == 'number':
        return [f32(value)]
    raw = value.encode('ascii') + b'\0'
    raw += b'\0' * (-len(raw) % 4)
    return [len(raw) // 4] + list(struct.unpack('<%dI' % (len(raw) // 4), raw))


TYPE_NAME = {(0, 'truth'): 'truth', (0, 'integer'): 'integer', (0, 'number'): 'number', (0, 'string'): 'string',
             (1, 'integer'): 'list(integer)', (2, 'integer'): 'list(list(integer))', (2, 'truth'): 'list(list(truth))',
             (4, 'integer'): 'list(list(list(list(integer))))'}


def kpwf(entity, title, members):
    payload = []
    for name, depth, base, value in members:
        words = enc(value, depth, base)
        payload += [entity, name_hash(name), name_hash(TYPE_NAME[(depth, base)]), len(words)] + words
    t = (title + '\0').encode('utf-16-le')
    return (struct.pack('<I', 5) + b'KPWF\0' + struct.pack('<II', 2, len(t) // 2) + t + struct.pack('<I', 4 * len(payload))
            + struct.pack('<%dI' % len(payload), *payload))


# ---------------------------------------------------------------- PROGRESS (LevelProgressState, member order)
# Save types: 0 Rorschach, 1 Nite Owl, 2 co-op P1 Rorschach, 3 co-op P1 Nite Owl. Scenes: 7 Nightclub, 8 Streets of Riot,
# 9 Bordello. Checkpoint 999 = the level finished. Pickup slots: Rorschach 15 .. 20, Nite Owl 16 .. 21 (src/kpw.h pickup_slot).
def progress(complete, lastcp, counters, tutorials, abil_p1, abil_p2):
    return kpwf(LPS_ID, 'Checkpoint Save Data', [
        ('_tdebugprint', 0, 'truth', False),
        ('m_blevelcompletelist', 2, 'integer', complete),
        ('m_ilastcheckpoint', 1, 'integer', lastcp),
        ('m_iknockedoverenemiesbythrowing', 0, 'integer', counters[0]),
        ('m_inumcounterattacks', 0, 'integer', counters[1]),
        ('m_inumfinishingmoves', 0, 'integer', counters[2]),
        ('m_inumdodgesorblocks', 0, 'integer', counters[3]),
        ('m_itutorialsseenlistlist', 2, 'integer', tutorials),
        ('_eabilityunlockedlistlist', 2, 'truth', abil_p1),
        ('_eplayer2abilityunlockedlistlist', 2, 'truth', abil_p2),
    ])


def pickups(first):
    return [first <= s <= first + 5 for s in range(42)]


BASE = dict(complete=[[7, 8, 9], [7, 8, 9], [7, 8, 9], []], lastcp=[999, 999, 999, 0], counters=[0, 0, 0, 0],
            tutorials=[[2, 51, 52, 53, 55, 56, 58, 60]], abil_p1=[pickups(15), pickups(16)], abil_p2=[[False] * 42, [False] * 42])


def reference_edit(v):
    """the edit profile_test.cpp applies: co-op P1 Nite Owl finishes Nightclub (checkpoint 801), Rorschach's PICKUP_1 locked,
    12 counter attacks, tutorials seen reset"""
    e = {k: [list(x) if isinstance(x, list) else x for x in val] for k, val in v.items()}
    e['complete'][3] = [7]
    e['lastcp'][3] = 801
    e['abil_p1'][0][15] = False
    e['counters'][1] = 12
    e['tutorials'] = [[] for _ in e['tutorials']]
    return e


# ---------------------------------------------------------------- SETTINGS (SettingsState, member order)
# button map [save device][player][logical button 0..40][3 codes], -1 = unbound. Device 0 X360 / PS3 pad, 1 keyboard and mouse
# (player 1 only), 2 generic PC pad, 3 .. 5 unused (two empty player lists each). Pad codes are GamepadButton 0..15; keyboard codes KeyboardKeys (DirectInput
# scan codes); 256 + n = mouse button n.
PAD = {0: 0, 1: 1, 2: 10, 3: 11, 4: 4, 5: 2, 6: 3, 7: 5, 11: 8, 12: 14, 13: 15, 18: 8, 21: 12, 22: 13, 23: 11, 24: 10, 25: 15,
       27: 14, 28: 9, 34: 7, 35: 6}
KEYS = {0: [200], 1: [208], 2: [28], 3: [1], 4: [1], 5: [203], 6: [205], 7: [59], 8: [57], 18: [199], 21: [211, 257],
        22: [207, 260], 23: [209, 258], 24: [33], 25: [16], 27: [18], 28: [57], 30: [17], 31: [31], 32: [30], 33: [32],
        36: [200], 37: [208], 38: [203], 39: [205]}


def player_map(binds):
    out = []
    for b in range(41):
        codes = binds.get(b, [])
        codes = [codes] if isinstance(codes, int) else list(codes)
        out.append(codes + [-1] * (3 - len(codes)))
    return out


def settings():
    pad = player_map(PAD)
    button_map = [[pad, pad], [player_map(KEYS), []], [pad, pad], [[], []], [[], []], [[], []]]
    return kpwf(SETTINGS_ID, 'User Settings', [
        ('_tdebugprint', 0, 'truth', False),
        ('m_nbrigtness', 0, 'number', 0.5),
        ('m_ncontrast', 0, 'number', 0.5),
        ('m_ngamma', 0, 'number', 0.5),
        ('m_nsaturation', 0, 'number', 0.5),
        ('m_ispeakertypevalue', 0, 'integer', 1),
        ('m_nmastervolumevalue', 0, 'number', 1.0),
        ('m_nsoundeffectsvolumevalue', 0, 'number', 1.0),
        ('m_nvoiceovervolumevalue', 0, 'number', 1.0),
        ('m_nmusicvolumevalue', 0, 'number', 1.0),
        ('m_tsubtitles', 0, 'truth', True),
        ('m_tkeyboardonly', 0, 'truth', False),
        ('m_imousesensitivity', 0, 'integer', 5),
        ('m_nmodifiedsensitivity', 0, 'number', 0.025500001385807991),  # the game's value for sensitivity 5 (float32 0x3CD0E561)
        ('m_ikeyboardcamerasensitivity', 0, 'integer', 5),
        ('m_nkeyboardcameramodifiedsensitivity', 0, 'number', 155.0),
        ('m_spccontrollerproductnameplayer1', 0, 'string', 'KEYBOARD_MOUSE'),
        ('m_spccontrollerproductnameplayer2', 0, 'string', 'Generic USB Gamepad 1'),
        ('m_emetadevicebuttonmap', 4, 'integer', button_map),
        ('m_tmetadevicebuttonmapdirty', 0, 'truth', False),
        ('m_ihorizontalcameranormallist', 2, 'integer', [[0, 0]] * 6),
        ('m_iverticalcameranormallist', 2, 'integer', [[0, 0]] * 6),
    ])


# ---------------------------------------------------------------- ReShade.log / ReShade.ini
GAME = 'C:\\Game\\Data\\Engine'
EFFECTS = ['Daltonize', 'Deband', 'DisplayDepth', 'LUT', 'UIMask'] + ['SweetFX\\' + n for n in (
    'ASCII', 'Border', 'CAS', 'CRT', 'Cartoon', 'ChromaticAberration', 'ColorMatrix', 'Compare', 'Curves', 'DPX', 'FXAA',
    'FakeHDR', 'FilmGrain', 'Layer', 'Levels', 'LiftGammaGain', 'LumaSharpen', 'Monochrome', 'Nostalgia', 'SMAA', 'Sepia',
    'Splitscreen', 'Technicolor', 'Technicolor2', 'Tonemap', 'Vibrance', 'Vignette')]


def reshade_log():
    assert len(EFFECTS) == 32
    t = [0]

    def line(level, text, tid=1000):
        t[0] += 7
        ms = t[0]
        return '12:%02d:%02d:%03d [%5d] | %-5s | %s\r\n' % (ms // 60000 % 60, ms // 1000 % 60, ms % 1000, tid, level, text)

    out = line('INFO', "Initializing crosire's ReShade version '6.8.0.2156' (32-bit) loaded from '%s\\d3d9.dll' into "
                       "'%s\\KapowMultiDEDRM.exe' ..." % (GAME, GAME))
    out += line('INFO', 'Initialized.')
    out += line('INFO', "Searching for add-ons (*.addon, *.addon32) in '%s' ..." % GAME)
    out += line('INFO', "Loading add-on from '%s\\watchmen_menu.addon32' ..." % GAME)
    out += line('INFO', 'Registered add-on "Watchmen Menu" using ReShade API version 20.')
    out += line('INFO', "Recreated runtime environment on runtime 01000000 ('%s\\ReShade.ini')." % GAME)
    for i, e in enumerate(EFFECTS):
        out += line('INFO', "Successfully compiled '%s\\reshade-shaders\\Shaders\\%s.fx' in 0.0%02d000 s." % (GAME, e, 10 + i),
                    tid=2000 + i % 3)
    out += line('WARN', 'Reference count for IDirect3DDevice9 object 01000010 (01000020) is inconsistent! Leaking resources ...')
    out += line('INFO', 'Exiting ...')
    out += line('WARN', 'Add-ons are still loaded! Application may crash on exit.')
    out += line('INFO', 'Finished exiting.')
    return out.encode('ascii')


def reshade_ini():
    lines = ['\ufeff[GENERAL]', 'EffectSearchPaths=.\\reshade-shaders\\Shaders\\**', 'NoDebugInfo=1', 'NoEffectCache=0',
             'PreprocessorDefinitions=RESHADE_DEPTH_LINEARIZATION_FAR_PLANE=1000.0,RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN=0,'
             'RESHADE_DEPTH_INPUT_IS_REVERSED=0,RESHADE_DEPTH_INPUT_IS_LOGARITHMIC=0',
             'PerformanceMode=0', 'PresetPath=.\\ReShadePreset.ini', 'TextureSearchPaths=.\\reshade-shaders\\Textures\\**', '',
             '[INPUT]', 'ForceShortcutModifiers=1', 'GamepadNavigation=0', 'InputProcessing=2', 'KeyEffects=0,0,0,0',
             'KeyOverlay=36,0,0,0', 'KeyReload=0,0,0,0', 'KeyScreenshot=44,0,0,0', '',
             '[OVERLAY]', 'ShowFPS=0', 'TutorialProgress=4', '',
             '[SCREENSHOT]', 'ClearAlpha=1', 'FileFormat=1', 'FileNaming=%AppName% %Date% %Time%_%Count%', 'SavePath=.\\', '']
    return '\r\n'.join(lines).encode('utf-8')


# ---------------------------------------------------------------- Bordello fragment stand-ins
def patch_values(src_dir):
    """(stream offset, old 4 bytes) of the two patch tables in src/bordello_patch.h"""
    text = open(os.path.join(src_dir, 'bordello_patch.h')).read()
    out = {}
    for table in ('kBordelloEnemiesPatch', 'kBordelloSoundPatch'):
        body = text.split(table, 1)[1].split('};', 1)[0]
        out[table] = [(int(m.group(1)), bytes(int(x, 16) for x in m.group(2).split(',')))
                      for m in re.finditer(r'\{\s*(\d+),\s*\{([^}]*)\}', body)]
    lens = {k: int(v) for k, v in re.findall(r'(k\w+(?:StreamLen|Parts)) = (\d+)', text)}
    return out, lens


def fragment(header, stream_len, parts, values):
    stream = bytearray(stream_len)
    for off, old in values:
        stream[off:off + 4] = old
    chunk = 10240
    assert (stream_len + chunk - 1) // chunk == parts
    out = bytearray(header) + struct.pack('<I', parts)
    for i in range(parts):
        part = stream[i * chunk:(i + 1) * chunk]
        out += struct.pack('<I', len(part)) + part
    return bytes(out)


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    out = argv[1]
    os.makedirs(out, exist_ok=True)
    files = {
        'PROGRESS.kpw': progress(**BASE),
        'PROGRESS_edited_py.kpw': progress(**reference_edit(BASE)),
        'SETTINGS.kpw': settings(),
        'ReShade_sample.log': reshade_log(),
        'ReShade_sample.ini': reshade_ini(),
    }
    if '--fragments' in argv[2:]:
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src')
        tables, lens = patch_values(src)
        # header: u32 4, u16, u32 name length, name incl. NUL, u16 0 (the shape of the game's two files; the test host only
        # needs the chunk table after it, and the Enemies header length fixes the file offsets its tweak test uses)
        def header(flag, name):
            return struct.pack('<IHI', 4, flag, len(name)) + name + b'\0\0'
        enemies_hdr = header(1, b'Bordello_Enemies\0')
        sound_hdr = header(0, b'\0')
        assert len(enemies_hdr) == 29 and len(sound_hdr) == 13
        files['enemies.fragment'] = fragment(enemies_hdr, lens['kEnemiesStreamLen'], lens['kEnemiesParts'],
                                             tables['kBordelloEnemiesPatch'])
        files['sound.fragment'] = fragment(sound_hdr, lens['kSoundStreamLen'], lens['kSoundParts'],
                                           tables['kBordelloSoundPatch'])
    for name, data in files.items():
        with open(os.path.join(out, name), 'wb') as f:
            f.write(data)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
