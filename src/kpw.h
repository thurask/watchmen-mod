// kpw.h - Watchmen Part 2 profile files (PROGRESS.kpw, SETTINGS.kpw): parser, writer, value model (0.2.0-preview2).
// C++ port of s14/work/kpw.py (spec_saves.md section 2). Pure code: no OS calls, no game memory, no logging, so the
// offline tests (test_host/profile_test.cpp) run exactly this code on the user's real files.
//
// File layout (read from code: ArchiveWin32 save thread 0x45EE99, load thread 0x45F006; measured on both real files):
//   u32 5, "KPWF\0", u32 version (2), u32 nChars, UTF-16LE title incl. NUL, u32 payloadBytes, payload words.
//   Payload = records [u32 entity fragment id][u32 property key hash][u32 type hash][u32 nWords][nWords x u32].
//   No checksum and no trailer (read from code). The game's loader does NOT bounds-check records (0x4D63AC), so
//   parse() refuses everything section 2.4 lists; write(parse(x)) == x byte for byte for every file parse() accepts.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

namespace kpw {

// name_hash (read from code FUN_00423CE8): bit-serial CRC, poly 0x04C11DB7, init 0, data bits LSB first, no final
// xor, over the bytes of the name each ANDed with 0xDF
static inline uint32_t name_hash(const char *s)
{
	uint32_t crc = 0;
	for (; *s; ++s)
	{
		const uint8_t b = (uint8_t)*s & 0xDF;
		for (int bit = 0; bit < 8; ++bit)
		{
			const uint32_t neg = crc & 0x80000000u;
			crc = (crc << 1) | ((b >> bit) & 1u);
			if (neg)
				crc ^= 0x04C11DB7u;
		}
	}
	return crc;
}

// ---------------------------------------------------------------- constants (measured: both real files; hashes = name_hash)
constexpr uint32_t kLpsId = 0x9B677B3Bu;       // LevelProgressState fragment id (PROGRESS.kpw entity)
constexpr uint32_t kSettingsId = 0x163975AEu;  // SettingsState fragment id (SETTINGS.kpw entity)
constexpr uint32_t kTruth = 0xFD034A24u, kInteger = 0x36604FF4u, kNumber = 0xBDA17DE4u, kString = 0x144B7B5Du;
constexpr uint32_t kListInt = 0x5520B06Fu, kListListInt = 0xCA625776u, kListListTruth = 0x7848543Du, kList4Int = 0x2BF20FB4u;
constexpr uint32_t kMaxListCount = 4096;       // section 2.4
constexpr size_t kMaxFileBytes = 1u << 20;     // the real files are 1055 and 4025 bytes

enum Base : uint8_t { B_TRUTH, B_INT, B_NUM, B_STR };
struct Prop { uint32_t entity; const char *name; uint32_t key; uint32_t type; uint8_t depth; Base base; };

// The 10 LevelProgressState and 22 SettingsState members, in member (= file) order (read from code: lifted member
// tables of LevelProgressState / SettingsState; key hashes measured in both files).
enum ProgressIdx { P_DEBUG, P_COMPLETE, P_LASTCP, P_THROWS, P_COUNTERS, P_FINISHERS, P_DODGES, P_TUTORIALS, P_ABIL, P_ABIL2, P_COUNT };
static const Prop kProgressProps[P_COUNT] = {
	{ kLpsId, "_tdebugprint", 0x20708C21u, kTruth, 0, B_TRUTH },
	{ kLpsId, "m_blevelcompletelist", 0x5C9D78EDu, kListListInt, 2, B_INT },
	{ kLpsId, "m_ilastcheckpoint", 0x012567D2u, kListInt, 1, B_INT },
	{ kLpsId, "m_iknockedoverenemiesbythrowing", 0x9F889292u, kInteger, 0, B_INT },
	{ kLpsId, "m_inumcounterattacks", 0xDAF0DCE6u, kInteger, 0, B_INT },
	{ kLpsId, "m_inumfinishingmoves", 0x098CA45Eu, kInteger, 0, B_INT },
	{ kLpsId, "m_inumdodgesorblocks", 0x3D36C52Cu, kInteger, 0, B_INT },
	{ kLpsId, "m_itutorialsseenlistlist", 0x85010454u, kListListInt, 2, B_INT },
	{ kLpsId, "_eabilityunlockedlistlist", 0xA90CAD03u, kListListTruth, 2, B_TRUTH },
	{ kLpsId, "_eplayer2abilityunlockedlistlist", 0x956295ACu, kListListTruth, 2, B_TRUTH },
};
static const Prop kSettingsProps[22] = {
	{ kSettingsId, "_tdebugprint", 0x20708C21u, kTruth, 0, B_TRUTH },
	{ kSettingsId, "m_nbrigtness", 0x0A6A6277u, kNumber, 0, B_NUM },
	{ kSettingsId, "m_ncontrast", 0x95C3F0D9u, kNumber, 0, B_NUM },
	{ kSettingsId, "m_ngamma", 0x29488993u, kNumber, 0, B_NUM },
	{ kSettingsId, "m_nsaturation", 0x29CEE68Du, kNumber, 0, B_NUM },
	{ kSettingsId, "m_ispeakertypevalue", 0xD7521581u, kInteger, 0, B_INT },
	{ kSettingsId, "m_nmastervolumevalue", 0x36E4F098u, kNumber, 0, B_NUM },
	{ kSettingsId, "m_nsoundeffectsvolumevalue", 0x199ADB56u, kNumber, 0, B_NUM },
	{ kSettingsId, "m_nvoiceovervolumevalue", 0xDAFBAD9Bu, kNumber, 0, B_NUM },
	{ kSettingsId, "m_nmusicvolumevalue", 0xFB4A77B3u, kNumber, 0, B_NUM },
	{ kSettingsId, "m_tsubtitles", 0x695C6F41u, kTruth, 0, B_TRUTH },
	{ kSettingsId, "m_tkeyboardonly", 0x15282AC0u, kTruth, 0, B_TRUTH },
	{ kSettingsId, "m_imousesensitivity", 0x2D5F51E6u, kInteger, 0, B_INT },
	{ kSettingsId, "m_nmodifiedsensitivity", 0x9B914FDBu, kNumber, 0, B_NUM },
	{ kSettingsId, "m_ikeyboardcamerasensitivity", 0xD6667BE8u, kInteger, 0, B_INT },
	{ kSettingsId, "m_nkeyboardcameramodifiedsensitivity", 0x381C8FC7u, kNumber, 0, B_NUM },
	{ kSettingsId, "m_spccontrollerproductnameplayer1", 0x812686F6u, kString, 0, B_STR },
	{ kSettingsId, "m_spccontrollerproductnameplayer2", 0x81268636u, kString, 0, B_STR },
	{ kSettingsId, "m_emetadevicebuttonmap", 0x37A4037Bu, kList4Int, 4, B_INT },
	{ kSettingsId, "m_tmetadevicebuttonmapdirty", 0x8DB2E010u, kTruth, 0, B_TRUTH },
	{ kSettingsId, "m_ihorizontalcameranormallist", 0xE7C17714u, kListListInt, 2, B_INT },
	{ kSettingsId, "m_iverticalcameranormallist", 0x3CFDE41Au, kListListInt, 2, B_INT },
};

// ---------------------------------------------------------------- file model
struct Record
{
	uint32_t entity, key, type;
	std::vector<uint32_t> w;   // value words (nWords = w.size())
	int known;                 // index into the property table of the file's kind, -1 = unknown key/type (kept verbatim)
};
struct File
{
	uint32_t entity = 0;              // expected entity of every record
	uint32_t nchars = 0;              // title length in UTF-16 units incl. NUL
	std::vector<uint8_t> title;       // 2 * nchars raw bytes
	std::vector<Record> recs;
	int unknown = 0;                  // records with unknown key / type (the game would skip them)
};

static inline const Prop *props_for(uint32_t entity, int &n)
{
	if (entity == kLpsId)
		return n = P_COUNT, kProgressProps;
	if (entity == kSettingsId)
		return n = 22, kSettingsProps;
	return n = 0, nullptr;
}

static inline bool fail(char *why, size_t wn, const char *msg)
{
	if (why && wn)
		snprintf(why, wn, "%s", msg);
	return false;
}

static inline uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void put32(std::vector<uint8_t> &o, uint32_t v)
{
	o.push_back((uint8_t)v); o.push_back((uint8_t)(v >> 8)); o.push_back((uint8_t)(v >> 16)); o.push_back((uint8_t)(v >> 24));
}

// walks one value of list^depth(base) starting at w[p]; returns false on any rule break (section 2.4)
static inline bool walk_value(const uint32_t *w, size_t n, size_t &p, int depth, Base base)
{
	if (p >= n)
		return false;
	if (depth > 0)
	{
		const uint32_t cnt = w[p++];
		if (cnt > kMaxListCount)
			return false;
		for (uint32_t i = 0; i < cnt; ++i)
			if (!walk_value(w, n, p, depth - 1, base))
				return false;
		return true;
	}
	if (base == B_TRUTH)
		return w[p++] <= 1u;
	if (base == B_STR)
	{
		const uint32_t nw = w[p++];
		if (nw == 0 || nw > 256 || p + nw > n)
			return false;
		// a NUL inside the last word (the game writes the bytes incl. NUL, NUL-padded to 4)
		const uint32_t last = w[p + nw - 1];
		if ((last & 0xFF000000u) && (last & 0x00FF0000u) && (last & 0x0000FF00u) && (last & 0x000000FFu))
			return false;
		p += nw;
		return true;
	}
	++p; // integer / number: any bit pattern
	return true;
}

// parse + validate (section 2.4). expect_entity: kLpsId or kSettingsId.
static inline bool parse(const uint8_t *d, size_t n, uint32_t expect_entity, File &f, char *why, size_t wn)
{
	f = File();
	f.entity = expect_entity;
	if (!d || n < 17)
		return fail(why, wn, n == 0 ? "the file is empty" : "the file is too short for a header");
	if (n > kMaxFileBytes)
		return fail(why, wn, "the file is larger than 1 MB");
	static const uint8_t magic[9] = { 5, 0, 0, 0, 'K', 'P', 'W', 'F', 0 };
	if (memcmp(d, magic, 9) != 0)
		return fail(why, wn, "bad magic (not a KPWF file)");
	const uint32_t version = rd32(d + 9);
	if (version != 2)
	{
		char m[80];
		snprintf(m, sizeof(m), "format version %u (only 2 is written by this game)", (unsigned)version);
		return fail(why, wn, m);
	}
	const uint32_t nch = rd32(d + 13);
	if (nch < 1 || nch > 64)
		return fail(why, wn, "bad title length");
	size_t p = 17;
	if (p + 2 * (size_t)nch + 4 > n)
		return fail(why, wn, "the title does not fit");
	f.nchars = nch;
	f.title.assign(d + p, d + p + 2 * (size_t)nch);
	p += 2 * (size_t)nch;
	const uint32_t size = rd32(d + p);
	p += 4;
	if (size % 4 != 0)
		return fail(why, wn, "payload size is not a multiple of 4");
	if ((size_t)size != n - p)
	{
		char m[120];
		snprintf(m, sizeof(m), "payload size %u does not end at the end of the file (%u bytes there)", (unsigned)size, (unsigned)(n - p));
		return fail(why, wn, m);
	}
	const size_t nw = size / 4;
	std::vector<uint32_t> words(nw);
	for (size_t i = 0; i < nw; ++i)
		words[i] = rd32(d + p + 4 * i);
	int np = 0;
	const Prop *props = props_for(expect_entity, np);
	size_t i = 0;
	while (i < nw)
	{
		if (i + 4 > nw)
			return fail(why, wn, "a record header runs past the end");
		Record r;
		r.entity = words[i];
		r.key = words[i + 1];
		r.type = words[i + 2];
		const uint32_t cnt = words[i + 3];
		if (cnt > nw - i - 4)
			return fail(why, wn, "a record's value runs past the end");
		if (r.entity != expect_entity)
		{
			char m[100];
			snprintf(m, sizeof(m), "a record belongs to entity %08X, expected %08X", (unsigned)r.entity, (unsigned)expect_entity);
			return fail(why, wn, m);
		}
		r.w.assign(words.begin() + (long)(i + 4), words.begin() + (long)(i + 4 + cnt));
		r.known = -1;
		for (int k = 0; k < np; ++k)
			if (props[k].key == r.key && props[k].type == r.type)
				r.known = k;
		if (r.known >= 0)
		{
			size_t q = 0;
			if (!walk_value(r.w.data(), r.w.size(), q, props[r.known].depth, props[r.known].base) || q != r.w.size())
			{
				char m[140];
				snprintf(m, sizeof(m), "%s does not decode to exactly its %u words (or breaks a value rule)", props[r.known].name, (unsigned)cnt);
				return fail(why, wn, m);
			}
		}
		else
			++f.unknown;
		f.recs.push_back(r);
		i += 4 + cnt;
	}
	return true;
}

static inline std::vector<uint8_t> write(const File &f)
{
	std::vector<uint8_t> o;
	static const uint8_t magic[9] = { 5, 0, 0, 0, 'K', 'P', 'W', 'F', 0 };
	o.insert(o.end(), magic, magic + 9);
	put32(o, 2);
	put32(o, f.nchars);
	o.insert(o.end(), f.title.begin(), f.title.end());
	size_t words = 0;
	for (const Record &r : f.recs)
		words += 4 + r.w.size();
	put32(o, (uint32_t)(words * 4));
	for (const Record &r : f.recs)
	{
		put32(o, r.entity);
		put32(o, r.key);
		put32(o, r.type);
		put32(o, (uint32_t)r.w.size());
		for (uint32_t v : r.w)
			put32(o, v);
	}
	return o;
}

// index of the record holding property k of the table (-1 if absent; -2 if it occurs more than once)
static inline int find(const File &f, int k)
{
	int at = -1;
	for (size_t i = 0; i < f.recs.size(); ++i)
		if (f.recs[i].known == k)
		{
			if (at >= 0)
				return -2;
			at = (int)i;
		}
	return at;
}

// ---------------------------------------------------------------- PROGRESS value model (section 2.2 / 4.3)
// Save types (SAVE_GAME_TYPE, read from code): 0 Rorschach, 1 Nite Owl, 2 co-op P1 Rorschach, 3 co-op P1 Nite Owl.
// Scenes (SCENE_ID): 7 Nightclub, 8 Streets of Riot, 9 Bordello.
struct Progress
{
	int32_t debugprint = 0;
	std::vector<std::vector<int32_t>> complete;   // [4] scene ids
	std::vector<int32_t> lastcp;                  // [4]
	int32_t counters[4] = { 0, 0, 0, 0 };         // throws, counter attacks, finishing moves, dodges / blocks
	std::vector<std::vector<int32_t>> tutorials;  // [activator] text indices
	std::vector<std::vector<uint8_t>> abil[2];    // [0] single player / co-op P1, [1] co-op player 2; each [2 heroes][42]
};
constexpr int kSaveTypes = 4, kAbilSlots = 42, kHeroes = 2;
// pickup slots (spec 4.3 table, derived from CharacterDef.fragment and matching the user's save, measured)
static inline int pickup_slot(int hero, int k) { return (hero == 0 ? 15 : 16) + k; } // k = 0..5 -> PICKUP_1..6
static const char *const kSaveTypeName[4] = { "Rorschach", "Nite Owl", "Co-op (P1 Rorschach)", "Co-op (P1 Nite Owl)" };
static const char *const kHeroName[2] = { "Rorschach", "Nite Owl" };
static const char *const kCounterName[4] = { "throws", "counters", "finishers", "dodges/blocks" };
static const char *const kPickupLevel[6] = { "Nightclub", "Nightclub", "Streets of Riot", "Streets of Riot", "Bordello", "Bordello" };
static inline const char *scene_label(int32_t id) { return id == 7 ? "Nightclub" : id == 8 ? "Streets of Riot" : id == 9 ? "Bordello" : nullptr; }

static inline bool dec_list_int(const std::vector<uint32_t> &w, size_t &p, std::vector<int32_t> &out)
{
	if (p >= w.size())
		return false;
	const uint32_t c = w[p++];
	if (c > kMaxListCount || p + c > w.size())
		return false;
	out.clear();
	for (uint32_t i = 0; i < c; ++i)
		out.push_back((int32_t)w[p++]);
	return true;
}

static inline bool decode_progress(const File &f, Progress &g, char *why, size_t wn)
{
	g = Progress();
	if (f.entity != kLpsId)
		return fail(why, wn, "not a PROGRESS file");
	int at[P_COUNT];
	for (int k = 0; k < P_COUNT; ++k)
	{
		at[k] = find(f, k);
		if (at[k] < 0)
		{
			char m[120];
			snprintf(m, sizeof(m), "%s is %s", kProgressProps[k].name, at[k] == -1 ? "missing" : "present more than once");
			return fail(why, wn, m);
		}
	}
	g.debugprint = (int32_t)f.recs[at[P_DEBUG]].w[0];
	for (int k = 0; k < 4; ++k)
		g.counters[k] = (int32_t)f.recs[at[P_THROWS + k]].w[0];
	size_t p = 0;
	if (!dec_list_int(f.recs[at[P_LASTCP]].w, p, g.lastcp))
		return fail(why, wn, "m_ilastcheckpoint does not decode");
	for (int k : { P_COMPLETE, P_TUTORIALS })
	{
		const std::vector<uint32_t> &w = f.recs[at[k]].w;
		std::vector<std::vector<int32_t>> &dst = k == P_COMPLETE ? g.complete : g.tutorials;
		p = 0;
		const uint32_t c = w[p++];
		for (uint32_t i = 0; i < c; ++i)
		{
			std::vector<int32_t> v;
			if (!dec_list_int(w, p, v))
				return fail(why, wn, "a list does not decode");
			dst.push_back(v);
		}
	}
	for (int l = 0; l < 2; ++l)
	{
		const std::vector<uint32_t> &w = f.recs[at[P_ABIL + l]].w;
		p = 0;
		const uint32_t c = w[p++];
		for (uint32_t i = 0; i < c; ++i)
		{
			const uint32_t ci = w[p++];
			std::vector<uint8_t> v;
			for (uint32_t j = 0; j < ci; ++j)
				v.push_back((uint8_t)w[p++]);
			g.abil[l].push_back(v);
		}
	}
	// the layout the editor relies on (section 4.2 counts): refuse anything else
	if (g.complete.size() != kSaveTypes || g.lastcp.size() != kSaveTypes)
		return fail(why, wn, "the completed-levels / last-checkpoint lists do not have 4 save types");
	for (int l = 0; l < 2; ++l)
	{
		if (g.abil[l].size() != kHeroes)
			return fail(why, wn, "an ability list does not have 2 heroes");
		for (const auto &v : g.abil[l])
			if (v.size() != kAbilSlots)
				return fail(why, wn, "an ability list does not have 42 slots");
	}
	if (g.tutorials.size() > 3)
		return fail(why, wn, "more than 3 tutorial lists");
	for (const auto &v : g.complete)
		if (v.size() > 256)
			return fail(why, wn, "a completed-levels list has more than 256 entries");
	for (const auto &v : g.tutorials)
		if (v.size() > 256)
			return fail(why, wn, "a tutorial list has more than 256 entries");
	return true;
}

static inline std::vector<uint32_t> enc_ll_int(const std::vector<std::vector<int32_t>> &v)
{
	std::vector<uint32_t> w;
	w.push_back((uint32_t)v.size());
	for (const auto &in : v)
	{
		w.push_back((uint32_t)in.size());
		for (int32_t x : in)
			w.push_back((uint32_t)x);
	}
	return w;
}

// replaces the words of the 10 known records with the model's values (record order, header and unknown records kept)
static inline bool encode_progress(File &f, const Progress &g, char *why, size_t wn)
{
	int at[P_COUNT];
	for (int k = 0; k < P_COUNT; ++k)
		if ((at[k] = find(f, k)) < 0)
			return fail(why, wn, "the base file lacks a PROGRESS property");
	f.recs[at[P_DEBUG]].w.assign(1, (uint32_t)(g.debugprint ? 1 : 0));
	for (int k = 0; k < 4; ++k)
		f.recs[at[P_THROWS + k]].w.assign(1, (uint32_t)g.counters[k]);
	{
		std::vector<uint32_t> w;
		w.push_back((uint32_t)g.lastcp.size());
		for (int32_t x : g.lastcp)
			w.push_back((uint32_t)x);
		f.recs[at[P_LASTCP]].w = w;
	}
	f.recs[at[P_COMPLETE]].w = enc_ll_int(g.complete);
	f.recs[at[P_TUTORIALS]].w = enc_ll_int(g.tutorials);
	for (int l = 0; l < 2; ++l)
	{
		std::vector<uint32_t> w;
		w.push_back((uint32_t)g.abil[l].size());
		for (const auto &in : g.abil[l])
		{
			w.push_back((uint32_t)in.size());
			for (uint8_t x : in)
				w.push_back(x ? 1u : 0u);
		}
		f.recs[at[P_ABIL + l]].w = w;
	}
	return true;
}

static inline bool equal(const Progress &a, const Progress &b)
{
	return a.debugprint == b.debugprint && a.complete == b.complete && a.lastcp == b.lastcp &&
		memcmp(a.counters, b.counters, sizeof(a.counters)) == 0 && a.tutorials == b.tutorials && a.abil[0] == b.abil[0] && a.abil[1] == b.abil[1];
}

// first property that differs (for log lines), or nullptr
static inline const char *first_difference(const Progress &a, const Progress &b)
{
	if (a.debugprint != b.debugprint) return kProgressProps[P_DEBUG].name;
	if (a.complete != b.complete) return kProgressProps[P_COMPLETE].name;
	if (a.lastcp != b.lastcp) return kProgressProps[P_LASTCP].name;
	for (int k = 0; k < 4; ++k)
		if (a.counters[k] != b.counters[k]) return kProgressProps[P_THROWS + k].name;
	if (a.tutorials != b.tutorials) return kProgressProps[P_TUTORIALS].name;
	if (a.abil[0] != b.abil[0]) return kProgressProps[P_ABIL].name;
	if (a.abil[1] != b.abil[1]) return kProgressProps[P_ABIL2].name;
	return nullptr;
}

static inline bool has_id(const std::vector<int32_t> &v, int32_t id)
{
	for (int32_t x : v)
		if (x == id)
			return true;
	return false;
}

static inline int pickups_unlocked(const Progress &g, int list, int hero)
{
	int n = 0;
	if ((size_t)list < 2 && (size_t)hero < g.abil[list].size())
		for (int k = 0; k < 6; ++k)
			n += (size_t)pickup_slot(hero, k) < g.abil[list][hero].size() && g.abil[list][hero][pickup_slot(hero, k)];
	return n;
}

static inline int tutorials_total(const Progress &g)
{
	int n = 0;
	for (const auto &v : g.tutorials)
		n += (int)v.size();
	return n;
}

// the backup manifest / list summary line (spec 3.2)
static inline void summary(const Progress &g, char *out, size_t n)
{
	int len = snprintf(out, n, "done");
	static const char *const tag[4] = { "R", "N", "C1", "C2" };
	for (size_t t = 0; t < g.complete.size() && t < 4 && len > 0 && (size_t)len < n; ++t)
	{
		len += snprintf(out + len, n - len, " %s[", tag[t]);
		for (size_t i = 0; i < g.complete[t].size() && (size_t)len < n; ++i)
			len += snprintf(out + len, n - len, "%s%d", i ? "," : "", (int)g.complete[t][i]);
		if ((size_t)len < n)
			len += snprintf(out + len, n - len, "]");
	}
	if (len > 0 && (size_t)len < n)
		len += snprintf(out + len, n - len, " | cp");
	for (size_t t = 0; t < g.lastcp.size() && len > 0 && (size_t)len < n; ++t)
		len += snprintf(out + len, n - len, "%s%d", t ? "/" : " ", (int)g.lastcp[t]);
	if (len > 0 && (size_t)len < n)
		snprintf(out + len, n - len, " | pickups R %d/6 N %d/6 | p2 R %d/6 N %d/6 | tutorials %d", pickups_unlocked(g, 0, 0), pickups_unlocked(g, 0, 1),
			pickups_unlocked(g, 1, 0), pickups_unlocked(g, 1, 1), tutorials_total(g));
}

// "Level select will offer" (spec 4.3 a; read from code 0x78DE69 / 0x78DFC2 / 0x78AA6F): a scene is playable if it
// is the first scene or the scene before it is complete; each button is enabled on its own (preview2 review fix: a gap,
// Streets of Riot complete without Nightclub, offers Nightclub and Bordello)
static inline bool scene_playable(const std::vector<int32_t> &done, int32_t id) { return id == 7 || has_id(done, id - 1); }
static inline void level_select_line(const std::vector<int32_t> &done, char *out, size_t n)
{
	int len = snprintf(out, n, "level select offers: Nightclub");
	if (scene_playable(done, 8) && len > 0 && (size_t)len < n)
		len += snprintf(out + len, n - len, ", Streets of Riot");
	if (scene_playable(done, 9) && len > 0 && (size_t)len < n)
		snprintf(out + len, n - len, ", Bordello");
}
// the last playable scene (the highest one level select offers) [inferred: MasterSceneCtrl.command_get_last_playable_scene,
// used by command_game_checkpoint_reached 0x74F382, returns the highest playable scene]
static inline int32_t last_playable(const std::vector<int32_t> &done)
{
	return scene_playable(done, 9) ? 9 : scene_playable(done, 8) ? 8 : 7;
}

// human-readable changes from a to b, one line each (spec 4.4); returns the number of lines (all counted, max stored)
static inline int describe_changes(const Progress &a, const Progress &b, char (*lines)[160], int max)
{
	int n = 0;
	auto add = [&](const char *s) { if (n < max) snprintf(lines[n], 160, "%s", s); ++n; };
	char m[160];
	for (int t = 0; t < kSaveTypes && (size_t)t < a.complete.size() && (size_t)t < b.complete.size(); ++t)
		if (a.complete[t] != b.complete[t])
			for (int32_t id = 7; id <= 9; ++id)
			{
				const bool was = has_id(a.complete[t], id), now = has_id(b.complete[t], id);
				if (was != now)
				{
					snprintf(m, sizeof(m), "%s: mark %s %s", kSaveTypeName[t], scene_label(id), now ? "complete" : "not complete");
					add(m);
				}
			}
	for (int t = 0; t < kSaveTypes && (size_t)t < a.lastcp.size() && (size_t)t < b.lastcp.size(); ++t)
		if (a.lastcp[t] != b.lastcp[t])
		{
			snprintf(m, sizeof(m), "%s: last checkpoint %d -> %d", kSaveTypeName[t], (int)a.lastcp[t], (int)b.lastcp[t]);
			add(m);
		}
	for (int l = 0; l < 2; ++l)
		for (int h = 0; h < kHeroes && (size_t)h < a.abil[l].size() && (size_t)h < b.abil[l].size(); ++h)
			for (int k = 0; k < 6; ++k)
			{
				const int s = pickup_slot(h, k);
				if ((size_t)s < a.abil[l][h].size() && (size_t)s < b.abil[l][h].size() && a.abil[l][h][s] != b.abil[l][h][s])
				{
					snprintf(m, sizeof(m), "%s PICKUP_%d (%s)%s: %s", kHeroName[h], k + 1, kPickupLevel[k], l ? ", co-op player 2" : "",
						b.abil[l][h][s] ? "unlock" : "lock");
					add(m);
				}
			}
	if (a.tutorials != b.tutorials)
	{
		snprintf(m, sizeof(m), "Tutorials seen: %d -> %d (%s)", tutorials_total(a), tutorials_total(b), tutorials_total(b) == 0 ? "reset" : "changed");
		add(m);
	}
	for (int k = 0; k < 4; ++k)
		if (a.counters[k] != b.counters[k])
		{
			snprintf(m, sizeof(m), "Counter %s: %d -> %d", kCounterName[k], (int)a.counters[k], (int)b.counters[k]);
			add(m);
		}
	if (a.debugprint != b.debugprint)
		add("_tdebugprint changed (not editable; unexpected)");
	// differences the lines above do not name (preview2 review fix): completed-levels lists that differ only in order or
	// in ids other than 7..9, ability flags outside the pickup slots, list sizes
	for (int t = 0; t < kSaveTypes && (size_t)t < a.complete.size() && (size_t)t < b.complete.size(); ++t)
		if (a.complete[t] != b.complete[t])
		{
			bool same79 = true;
			for (int32_t id = 7; id <= 9; ++id)
				same79 = same79 && has_id(a.complete[t], id) == has_id(b.complete[t], id);
			if (same79)
			{
				snprintf(m, sizeof(m), "%s: completed-levels list differs in order or in other ids", kSaveTypeName[t]);
				add(m);
			}
		}
	int other = 0;
	for (int l = 0; l < 2; ++l)
		for (int h = 0; (size_t)h < a.abil[l].size() && (size_t)h < b.abil[l].size(); ++h)
			for (size_t s = 0; s < a.abil[l][h].size() && s < b.abil[l][h].size(); ++s)
			{
				bool pick = false;
				for (int k = 0; k < 6 && h < kHeroes; ++k)
					pick = pick || (size_t)pickup_slot(h, k) == s;
				other += !pick && a.abil[l][h][s] != b.abil[l][h][s];
			}
	if (other)
	{
		snprintf(m, sizeof(m), "Other ability flags (not pickups, not editable here): %d differ", other);
		add(m);
	}
	if (n == 0 && !equal(a, b))
	{
		const char *d = first_difference(a, b);
		snprintf(m, sizeof(m), "Other differences: %s", d ? d : "(list sizes)");
		add(m);
	}
	return n;
}

// ---------------------------------------------------------------- SETTINGS view (read only; spec 4.7)
// One display line per known record; returns the number of lines written.
static inline int settings_lines(const File &f, char (*lines)[200], int max)
{
	int n = 0;
	for (const Record &r : f.recs)
	{
		if (n >= max)
			break;
		char *o = lines[n++];
		if (r.known < 0)
		{
			snprintf(o, 200, "unknown record key %08X type %08X (%u words, kept)", (unsigned)r.key, (unsigned)r.type, (unsigned)r.w.size());
			continue;
		}
		const Prop &p = kSettingsProps[r.known];
		if (p.depth == 0 && p.base == B_NUM)
		{
			float v;
			memcpy(&v, &r.w[0], 4);
			snprintf(o, 200, "%s = %g", p.name, (double)v);
		}
		else if (p.depth == 0 && (p.base == B_INT || p.base == B_TRUTH))
			snprintf(o, 200, "%s = %d", p.name, (int)(int32_t)r.w[0]);
		else if (p.depth == 0 && p.base == B_STR)
		{
			char s[128] = "";
			const size_t bytes = (r.w.size() - 1) * 4;
			for (size_t i = 0; i < bytes && i < sizeof(s) - 1; ++i)
			{
				const char c = (char)(r.w[1 + i / 4] >> (8 * (i % 4)));
				s[i] = c;
				s[i + 1] = 0;
				if (!c)
					break;
			}
			snprintf(o, 200, "%s = \"%s\"", p.name, s);
		}
		else if (p.key == 0x37A4037Bu)
		{
			// devices x players x buttons x codes (toolkit button_map decoding, step4_r6)
			uint32_t d0 = r.w.size() > 0 ? r.w[0] : 0, d1 = r.w.size() > 1 ? r.w[1] : 0, d2 = r.w.size() > 2 ? r.w[2] : 0, d3 = r.w.size() > 3 ? r.w[3] : 0;
			snprintf(o, 200, "%s = %u x %u x %u x %u (devices x players x buttons x codes; %u words)", p.name, (unsigned)d0, (unsigned)d1,
				(unsigned)d2, (unsigned)d3, (unsigned)r.w.size());
		}
		else
		{
			const uint32_t outer = r.w.empty() ? 0 : r.w[0];
			const uint32_t inner = r.w.size() > 1 ? r.w[1] : 0;
			snprintf(o, 200, "%s = %u lists x %u values", p.name, (unsigned)outer, (unsigned)inner);
		}
	}
	return n;
}

} // namespace kpw
