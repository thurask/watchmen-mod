// ai_test.cpp - 0.2.0-preview6 ai_heroes group: unit tests of src/ai.h (dance picks, practice / clear-room classification, hero speed,
// swap and weapon refusals, best hit chain, counter / finisher state ids, the probe header) and of the data in src/ai_anim_table.h,
// plus the four new signatures in src/ai_sigs.h. With the exe as argument (run_tests.sh passes WM_EXE when set) the signatures and the
// three float constants are compared with the exe bytes. No game: plain data. Run by run_tests.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>
#include <vector>
#include "../src/ai.h"
#include "../src/ai_sigs.h"

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_ok; printf("  ok   : "); } else { ++g_fail; printf("  FAIL : "); } printf(__VA_ARGS__); printf("\n"); } while (0)

// minimal PE reader: the bytes at a virtual address of the exe file (ImageBase 0x400000)
static std::vector<uint8_t> g_exe;
static bool exe_bytes(uint32_t va, uint8_t *out, size_t n)
{
	if (g_exe.size() < 0x400)
		return false;
	const uint32_t pe = *reinterpret_cast<const uint32_t *>(&g_exe[0x3C]);
	const uint16_t nsec = *reinterpret_cast<const uint16_t *>(&g_exe[pe + 6]), opt = *reinterpret_cast<const uint16_t *>(&g_exe[pe + 20]);
	const uint32_t base = *reinterpret_cast<const uint32_t *>(&g_exe[pe + 24 + 28]);
	const uint32_t rva = va - base;
	for (int i = 0; i < nsec; ++i)
	{
		const uint8_t *sh = &g_exe[pe + 24 + opt + 40 * i];
		const uint32_t vsz = *reinterpret_cast<const uint32_t *>(sh + 8), vad = *reinterpret_cast<const uint32_t *>(sh + 12),
			rsz = *reinterpret_cast<const uint32_t *>(sh + 16), rpt = *reinterpret_cast<const uint32_t *>(sh + 20);
		if (rva >= vad && rva + n <= vad + (vsz > rsz ? vsz : rsz) && rva - vad + n <= rsz && rpt + (rva - vad) + n <= g_exe.size())
		{
			memcpy(out, &g_exe[rpt + (rva - vad)], n);
			return true;
		}
	}
	return false;
}

int main(int argc, char **argv)
{
	printf("== ai_anim_table.h: classes and levels (research 2.4) [data]\n");
	{
		CHECK(ai::kClassCount == 5 && ai::class_info(0) && ai::class_info(1) && ai::class_info(3) && ai::class_info(5) && ai::class_info(10) && !ai::class_info(7),
			"five body classes: Rorschach 0, NiteOwl 1, Enemy01 3, EnemyBig 5, Enemy04 10 (face class 7 is not one)");
		CHECK(ai::class_info(3)->states == 238 && ai::class_info(10)->states == 254 && ai::class_info(5)->states == 184 && ai::class_info(1)->states == 305 &&
			ai::class_info(0)->states == 309, "state counts 238 / 254 / 184 / 305 / 309");
		bool beckon = true;
		for (int i = 0; i < ai::kClassCount; ++i)
			beckon &= ai::class_has_id(ai::kClasses[i].class_id, 70);
		CHECK(beckon, "every class has Beckon (state id 70)");
		bool taunts = true;
		for (int32_t id = 59; id <= 63; ++id)
			taunts &= ai::class_has_id(10, id) && !ai::class_has_id(3, id) && !ai::class_has_id(5, id);
		CHECK(taunts, "Twilight taunts 59..63 only in Enemy04 (dominatrices, Twilight Lady)");
		CHECK(ai::class_has_id(0, 12) && !ai::class_has_id(1, 12) && ai::class_has_id(3, 12),
			"Pickup Weapon (12): Rorschach and Enemy01 have it, Nite Owl does not (weapons for Nite Owl: not feasible)");
		const ai::LevelInfo *b = ai::level_info(9), *n = ai::level_info(7), *st = ai::level_info(8);
		CHECK(b && n && st && !ai::level_info(1), "levels: Nightclub 7, Streets of Riot 8, Bordello 9 (Part 1 scene 1 not in the table)");
		int dom = -1, tl = -1, fast = -1;
		float fast_speed = 0.0f;
		for (int i = 0; b && i < b->n; ++i)
		{
			if (!strcmp(b->chars[i].type, "DOMINATRICE"))
				dom = b->chars[i].placed * 100 + b->chars[i].class_id;
			if (!strcmp(b->chars[i].type, "TWILIGHT_LADY"))
				tl = b->chars[i].placed * 100 + b->chars[i].class_id;
		}
		for (int i = 0; st && i < st->n; ++i)
			if (!strcmp(st->chars[i].type, "THUG_FAST"))
				fast = st->chars[i].placed * 100 + st->chars[i].class_id, fast_speed = st->chars[i].speed;
		CHECK(dom == 9210 && tl == 1410 && fast == 3503 && fabsf(fast_speed - 1.2f) < 1e-6f, "Bordello DOMINATRICE x92 class 10, TWILIGHT_LADY x14 class 10; Streets THUG_FAST x35 class 3 at 1.2 (%d %d %d %.2f)", dom, tl, fast, fast_speed);
		int named = 0;
		for (int i = 0; i < ai::kClassCount; ++i)
			named += ai::kClasses[i].nnamed;
		CHECK(ai::class_info(3)->nnamed == 33 && ai::class_info(10)->nnamed == 43 && ai::class_info(5)->nnamed == 21 && named == 33 + 43 + 21 + 13 + 16,
			"idle / fidget / gesture states for the next build's by-name list: Enemy01 33, Enemy04 43, EnemyBig 21, NiteOwl 13, Rorschach 16");
	}

	printf("== dance picks (research 2.2)\n");
	{
		CHECK(ai::dance_pick(59, 10, 0) == 59 && ai::dance_pick(59, 3, 0) == 70 && ai::dance_pick(59, 5, 7) == 70, "Twilight taunt A: 59 for class 10, Beckon for 3 / 5");
		CHECK(ai::dance_pick(9, 3, 0) == 9 && ai::dance_pick(9, 10, 0) == 9 && ai::dance_pick(70, 1, 0) == 70, "fighting stance 9 where the class has it; Beckon for heroes");
		bool mixed = true, seen59 = false, seen70 = false;
		for (uint32_t seed = 0; seed < 12; ++seed)
		{
			const int32_t a = ai::dance_pick(ai::kMixed, 10, seed), b = ai::dance_pick(ai::kMixed, 3, seed);
			mixed &= ((a >= 59 && a <= 63) || a == 70) && (b == 70 || b == 9);
			seen59 |= a == 59, seen70 |= a == 70;
		}
		CHECK(mixed && seen59 && seen70, "Mixed: each enemy one of its own class's moves (all six of class 10 reachable)");
		CHECK(ai::dance_pick(70, 6, 0) == -1 && ai::dance_pick(ai::kMixed, 99, 3) == -1, "unknown class (6 = EN3, not in the Part 2 data): nothing to play");
		CHECK(ai::dance_needs_force(9, 59, 0, 50.0f) && !ai::dance_needs_force(59, 59, 0, 50.0f) && !ai::dance_needs_force(9, 59, 2, 50.0f) &&
			!ai::dance_needs_force(9, 59, 0, 0.0f) && !ai::dance_needs_force(9, -1, 0, 50.0f), "re-force only standing, alive and playing something else");
		bool labels = ai::kMoves[0].id == ai::kMixed && ai::kMoves[1].id == ai::kRandAny && ai::kMoves[2].id == ai::kRandDance && ai::kMoves[3].id == ai::kRandFidget;
		for (int i = 4; i < ai::kMoveCount; ++i)
			labels &= ai::class_has_id(10, ai::kMoves[i].id) || ai::data_dance(ai::kMoves[i].id);
		CHECK(labels && !strcmp(ai::move_label(61), ai::kMoves[8].label), "dropdown: Mixed, the three random choices (preview25), then moves that Enemy04 has or "
			"the dance data adds");
		// 0.2.0-preview23: the cage dances (states 64 .. 66, variant test 5 data)
		CHECK(ai::dance_pick(64, 10, 0, true) == 64 && ai::dance_pick(66, 10, 0, true) == 66 && ai::dance_pick(64, 10, 0, false) == 70 &&
			ai::dance_pick(65, 3, 0, true) == 70, "preview23: cage dance 64 / 66 for dominatrices with the dance data; without it, or for another class, Beckon");
		bool seen64 = false, ok_nodata = true;
		for (uint32_t seed = 0; seed < 27; ++seed)
		{
			seen64 |= ai::dance_pick(ai::kMixed, 10, seed, true) == 64;
			ok_nodata &= !ai::data_dance(ai::dance_pick(ai::kMixed, 10, seed, false));
		}
		CHECK(seen64 && ok_nodata, "preview23: Mixed reaches the cage dances only with the dance data");
		CHECK(ai::kMoves[ai::kMoveCount - 1].id == 66 && ai::kMoves[ai::kMoveCount - 3].id == 64, "preview23: the three cage dances are listed last");
		// 0.2.0-preview25: the random choices
		{
			int32_t pool[48];
			const int nA = ai::random_pool(ai::kRandAny, 10, true, true, pool);
			bool all = nA == 5 + 1 + 3 + 1 + 26;
			for (int32_t id : { 59, 63, 70, 64, 66, 9, 90, 115 })
			{
				bool f = false;
				for (int i = 0; i < nA; ++i) f |= pool[i] == id;
				all &= f;
			}
			CHECK(all, "preview25: Random any, class 10 with both data sets: 5 taunts, Beckon, 3 cage dances, the fighting stance, 26 fidgets (%d)", nA);
			const int nA0 = ai::random_pool(ai::kRandAny, 10, false, false, pool);
			bool nodata = nA0 == 7;
			for (int i = 0; i < nA0; ++i) nodata &= !ai::data_dance(pool[i]) && !ai::data_fidget(pool[i]);
			CHECK(nodata, "preview25: without the data: taunts, Beckon, fighting stance only (%d)", nA0);
			const int n3 = ai::random_pool(ai::kRandAny, 3, true, true, pool);
			CHECK(n3 == 2 && pool[0] == 70 && pool[1] == 9, "preview25: Random any, class 3: Beckon and the fighting stance (no data states)");
			CHECK(ai::random_pool(ai::kRandDance, 10, true, false, pool) == 3 && pool[0] == 64 && ai::random_pool(ai::kRandDance, 10, false, true, pool) == 1 && pool[0] == 70 &&
				ai::random_pool(ai::kRandDance, 3, true, true, pool) == 1 && pool[0] == 70, "preview25: Random cage dance: 64 .. 66 for class 10 with the data, else Beckon");
			CHECK(ai::random_pool(ai::kRandFidget, 10, false, true, pool) == 26 && pool[0] == 90 && pool[25] == 115 &&
				ai::random_pool(ai::kRandFidget, 10, true, false, pool) == 1 && pool[0] == 9 && ai::random_pool(ai::kRandFidget, 0, true, true, pool) == 1 && pool[0] == (ai::class_has_id(0, 9) ? 9 : 70),
				"preview25: Random idle / fidget: 90 .. 115 for class 10 with the data; else the fighting stance where the class has it, else Beckon");
			CHECK(ai::random_pool(ai::kRandAny, 99, true, true, pool) == 0 && ai::random_pick(ai::kRandFidget, 99, 1, -1, true, true) == -1,
				"preview25: unknown class: nothing");
			bool norepeat = true, in = true;
			int seen[26] = {};
			int32_t prev = -1;
			for (uint32_t k = 1; k <= 400; ++k)
			{
				const int32_t id = ai::random_pick(ai::kRandFidget, 10, 0x1234u * 2654435761u + k, prev, true, true);
				norepeat &= id != prev;
				in &= ai::data_fidget(id);
				if (ai::data_fidget(id)) ++seen[id - 90];
				prev = id;
			}
			int hit = 0;
			for (int c : seen) hit += c > 0;
			CHECK(norepeat && in && hit == 26, "preview25: 400 picks: never the same twice in a row, all 26 fidgets reached (%d)", hit);
			CHECK(ai::random_pick(ai::kRandDance, 3, 5, 70, true, true) == 70, "preview25: a pool of one repeats (Beckon)");
			CHECK(ai::random_hold_ms(9) == 8000 && ai::random_hold_ms(70) == 8000 && ai::random_hold_ms(64) == 120000 && ai::random_hold_ms(100) == 120000,
				"preview25: looping stance / Beckon hold 8 s, the others end on their own (120 s safety)");
			CHECK(!strcmp(ai::move_label(101), "Idle / fidget (Bordello data)") && ai::random_choice(-3) && ai::random_choice(-5) && !ai::random_choice(ai::kMixed),
				"preview25: labels and the random-choice test");
		}
	}

	printf("== practice and clear-room classification (research 1.3, 3.2)\n");
	{
		ai::PrIn p = { true, 100.0f, 0, true, 0, false, 0 };
		CHECK(ai::practice_classify(p) == ai::PR_TRACK, "eligible enemy, Enemy root behaviour, no forced state, standing: becomes a dummy");
		ai::PrIn q = p;
		q.forced = 5;
		CHECK(ai::practice_classify(q) == ai::PR_SCRIPT, "forced state 5 (FOLLOW_PIVOT): skipped (script)");
		q = p, q.enemy_root = false;
		CHECK(ai::practice_classify(q) == ai::PR_SCRIPT, "another root behaviour (Underboss / tutorial): skipped (script)");
		q = p, q.slave = true;
		ai::PrIn r = p;
		r.phys = 3;
		CHECK(ai::practice_classify(q) == ai::PR_BUSY && ai::practice_classify(r) == ai::PR_BUSY, "paired move / physics state 3: busy this round");
		q = p, q.eligible = false;
		r = p, r.health = 0.0f;
		ai::PrIn t = p;
		t.placeholder = 1;
		CHECK(ai::practice_classify(q) == ai::PR_SKIP && ai::practice_classify(r) == ai::PR_SKIP && ai::practice_classify(t) == ai::PR_SKIP,
			"hero / boss (not eligible), dead, placeholder: left alone");
		ai::ClearIn c = { true, false, true, false, 0, 0, 0.0f, true, false, 0 };
		CHECK(ai::clear_classify(c) == ai::CL_KNOCK, "clear: an eligible living enemy in range is knocked out");
		ai::ClearIn d = c;
		d.min_health = 1.0f;
		ai::ClearIn e = c;
		e.invulnerable = 1;
		ai::ClearIn f = c;
		f.damage_state = 1;
		CHECK(ai::clear_classify(d) == ai::CL_KEPT && ai::clear_classify(e) == ai::CL_PROT && ai::clear_classify(f) == ai::CL_PROT,
			"min health > 0: kept alive by the level; invulnerable / damage state 1: protected");
		d = c, d.slave = true;
		e = c, e.phys = 3;
		f = c, f.in_range = false;
		CHECK(ai::clear_classify(d) == ai::CL_BUSY && ai::clear_classify(e) == ai::CL_BUSY && ai::clear_classify(f) == ai::CL_FAR, "in a move: retried; out of range: counted");
		d = c, d.versus_opponent = true;
		e = c, e.alive = false;
		CHECK(ai::clear_classify(d) == ai::CL_SKIP && ai::clear_classify(e) == ai::CL_SKIP, "versus opponent and the dead: skipped");
		CHECK(ai::kKillDamage == 100000.0f && ai::kClearPerFrame == 24 && ai::kClearRetryMs == 3000, "100000 damage (the game's own kill), 24 per frame, 3 s of retries");
	}

	printf("== hero speed (research 4)\n");
	{
		CHECK(ai::speed_target(1.0f, 1.25f) == 1.25f && fabsf(ai::speed_target(1.2f, 1.5f) - 1.8f) < 1e-6f && ai::speed_target(1.0f, 3.0f) == 1.5f && ai::speed_target(1.0f, 0.1f) == 0.5f,
			"target = own value x factor, factor clamped 0.5 .. 1.5");
		CHECK(ai::speed_target(1.0f, NAN) == 1.0f && !ai::speed_needs_write(1.25f, 1.25005f) && ai::speed_needs_write(1.0f, 1.25f), "NaN factor = 1; writes only on a change > 1e-4");
		CHECK(ai::hero_body_class(0) && ai::hero_body_class(1) && !ai::hero_body_class(7) && !ai::hero_body_class(3), "only the heroes' body classes 0 / 1 (not a face class)");
		CHECK(ai::speed_orig_sane(1.0f) && ai::speed_orig_sane(1.2f) && !ai::speed_orig_sane(0.0f) && !ai::speed_orig_sane(NAN), "own value 1.0 / 1.2 accepted, 0 / NaN not");
	}

	printf("== swap and weapon refusals (research 5, 6)\n");
	{
		ai::SwapIn s = {};
		s.game_mode = 1, s.level_ok = true, s.both_found = true, s.health[0] = s.health[1] = 50.0f, s.dist = 5.0f;
		CHECK(ai::swap_refusal(s) == nullptr, "mode 1, both heroes free and 5 m apart: allowed");
		ai::SwapIn x = s;
		x.game_mode = 3;
		CHECK(ai::swap_refusal(x) && strstr(ai::swap_refusal(x), "co-op"), "co-op refused: %s", ai::swap_refusal(x));
		x = s, x.pvp = 1;
		CHECK(ai::swap_refusal(x) && strstr(ai::swap_refusal(x), "versus"), "versus begun refused");
		x = s, x.dist = 31.0f;
		CHECK(ai::swap_refusal(x) && strstr(ai::swap_refusal(x), "within 30 m"), "partner 31 m away refused");
		x = s, x.phys[1] = 2;
		ai::SwapIn y = s;
		y.locked[0] = true;
		ai::SwapIn z = s;
		z.slave[1] = true;
		CHECK(ai::swap_refusal(x) && ai::swap_refusal(y) && ai::swap_refusal(z), "ragdoll, locked, paired move refused");
		x = s, x.health[1] = 0.0f;
		y = s, y.busy = true;
		z = s, z.loading = true;
		CHECK(ai::swap_refusal(x) && ai::swap_refusal(y) && ai::swap_refusal(z), "dead partner, swap running, loading refused");
		CHECK(ai::ctrl_index_for_type(0) == 0 && ai::ctrl_index_for_type(1) == 1 && ai::ctrl_index_for_type(33) == -1, "ctrl 0 Rorschach, 1 Nite Owl (command_game_event 1)");
		CHECK(ai::weapon_refusal(0, 0, false, false) == nullptr && !strcmp(ai::weapon_refusal(1, 0, false, false), "Nite Owl has no weapon moves in this game"),
			"weapons: Rorschach standing allowed; Nite Owl refused with the reason");
		CHECK(ai::weapon_refusal(0, 1, false, false) && ai::weapon_refusal(0, 0, true, false) && ai::weapon_refusal(0, 0, false, true), "in the air, paired move, locked refused");
		// "Drop weapon": only the busy test is waived; physics state 3 (paired move / placed animation) with the paired-move or the
		// cutscene flag must still refuse, with that reason and not the busy one
		CHECK(ai::weapon_refusal(0, 1, false, false, true) == nullptr && ai::weapon_refusal(0, 3, false, false, true) == nullptr,
			"drop: allowed while moving (physics state 1 or 3, no paired move, no hold)");
		CHECK(!strcmp(ai::weapon_refusal(0, 3, true, false, true), "Rorschach is in a paired move") &&
			!strcmp(ai::weapon_refusal(0, 3, false, true, true), "a cutscene or scripted sequence holds the player") &&
			!strcmp(ai::weapon_refusal(0, 0, true, true, true), "Rorschach is in a paired move"),
			"drop: paired move and cutscene still refused while moving (state 3), paired move reported first");
		CHECK(!strcmp(ai::weapon_refusal(0, 3, true, true, false), "Rorschach is busy (in the air, ragdoll, animation or charge)") &&
			!strcmp(ai::weapon_refusal(1, 3, true, true, true), "Nite Owl has no weapon moves in this game") &&
			!strcmp(ai::weapon_refusal(2, 0, false, false, true), "no human-controlled Rorschach"),
			"take / spawn: busy first while moving; hero checks come before everything for a drop too");
		int bordello = 0;
		for (int i = 0; i < ai::kWeaponLineCount; ++i)
			bordello += ai::kWeapons[i].scene_id == 9;
		CHECK(bordello == 2 && ai::kTakeRange == 4.0f, "weapon table: two Bordello lines (dominatrices, gimps); take range 4 m");
		CHECK(ai::tours_of(9) && ai::tours_of(9)->unskippable == 75 && ai::tours_of(9)->tours == 98 && ai::tours_of(7)->unskippable == 34 && !ai::tours_of(1),
			"camera scenes: Bordello 75 of 98 unskippable, Nightclub 34 of 62");
	}

	printf("== session stats: best chain, finisher kinds, victim states (research 8)\n");
	{
		ai::Chain c = {};
		const uint32_t gap = ai::chain_gap_frames(1.0f / 60.0f);
		CHECK(gap == 180 && ai::chain_gap_frames(0.0f) == 180 && ai::chain_gap_frames(1.0f / 30.0f) == 90 && ai::chain_gap_frames(0.5f) == 10,
			"gap = 3 s of game time in frames (60 fps 180, 30 fps 90, clamped >= 10)");
		const uint32_t frames[] = { 100, 150, 300, 470, 700, 701, 702 };
		for (uint32_t f : frames)
			ai::chain_hit(c, f, gap);
		CHECK(c.best == 4 && c.cur == 3, "hits at 100,150,300,470 (each within 180 frames) = 4; 700 starts again: best 4, current 3 (got %ld / %ld)", c.best, c.cur);
		ai::chain_break(c);
		ai::chain_hit(c, 703, gap);
		CHECK(c.cur == 1 && c.best == 4, "a real hit taken breaks the chain; the next hit starts at 1");
		CHECK(ai::finisher_kind(3) == ai::FIN_FINISHER && ai::finisher_kind(0x1D) == ai::FIN_STOMP && ai::finisher_kind(4) == ai::FIN_OTHER, "_ilastspecialaction 3 finisher, 0x1D stomp");
		CHECK(ai::counter_victim_state(10) && ai::counter_victim_state(27) && ai::counter_victim_state(81) && !ai::counter_victim_state(33) &&
			ai::finish_victim_state(8) && ai::finish_victim_state(33) && ai::finish_victim_state(83) && !ai::finish_victim_state(10),
			"COUNTER_ATTACK_VICTIM ids 10, 27..32, 55, 57, 71, 72, 81; FINISH_MOVE_VICTIM 8, 33..38, 56, 79, 80, 82, 83");
		char b[160];
		ai::probe_first_line(b, sizeof(b), "0.2.0-preview6", "npc", "2026-10-10 12:00:00", 4242, 9);
		CHECK(!strcmp(b, "watchmen_menu 0.2.0-preview6 probe ai_npc v1 2026-10-10 12:00:00 frame 4242 level 9"), "probe first line: %s", b);
	}

	printf("== ai_sigs.h: the four patch sites and the kill helpers (research 1.2, 3.1, 8.2)\n");
	{
		const game::Signature *sg[6] = { &game::kSigEnemyReact, &game::kSigLogFinisher, &game::kSigLogCombo, &game::kSigAchThrown, &game::kSigStructNew, &game::kSigStructDestroy };
		CHECK(game::kSigEnemyReact.va == game::kEnemyReact && game::kSigLogFinisher.va == game::kLogFinisher && game::kSigLogCombo.va == game::kLogCombo &&
			game::kSigAchThrown.va == game::kAchThrown, "each signature starts at its patch site");
		CHECK(!memcmp(game::kSigEnemyReact.bytes, "\x55\x8B\xEC\x83\xEC\x3C", 6) && !memcmp(game::kSigLogFinisher.bytes, "\x55\x8B\xEC\x83\xEC\x20", 6) &&
			!memcmp(game::kSigLogCombo.bytes, "\x55\x8B\xEC\x83\xEC\x20", 6) && !memcmp(game::kSigAchThrown.bytes, "\x55\x8B\xEC\x51\x51", 5),
			"stolen bytes are whole instructions: push ebp; mov ebp,esp; sub esp,imm8 (6) / push ecx x2 (5)");
		CHECK(game::kEnemyReactStolen == 6 && game::kLogFinisherStolen == 6 && game::kLogComboStolen == 6 && game::kAchThrownStolen == 5, "stolen lengths 6 / 6 / 6 / 5");
		// the patch: E9 rel32 (+ 90); the trampoline's jump lands right behind the stolen bytes
		uint8_t p[6];
		const uint32_t hook = 0x6F801234;
		p[0] = 0xE9;
		const int32_t rel = (int32_t)(hook - (game::kEnemyReact + 5));
		memcpy(p + 1, &rel, 4);
		p[5] = 0x90;
		int32_t back;
		memcpy(&back, p + 1, 4);
		CHECK((uint32_t)(game::kEnemyReact + 5 + back) == hook, "E9 rel32 decodes to the hook");
		CHECK(game::kHashSetPause == 0x0682706B && game::kHashSetMovement == 0xFF19AA2F && game::kHashForceAnim == 0x1FB9A3BD && game::kHashGiveDamage == 0x6EF816A1 &&
			game::kHashPmReset == 0x905A5BC1 && game::kHashActivateCtrl == 0x22213C24 && game::kHashForceDropWeapon == 0xAAAEA81C && game::kHashDoActualPickup == 0x0E4AC202,
			"command hashes as registered (set_pause, set_movement, force_anim_always, give_damage, reset, activate_player_ctrl, force_drop_weapon, do_actual_pickup)");
		const char *exe = argc > 1 ? argv[1] : nullptr;
		FILE *fp = exe && *exe ? fopen(exe, "rb") : nullptr;
		if (!exe || !*exe)
			printf("  exe byte check SKIPPED (no exe given; run_tests.sh passes $WM_EXE)\n");
		else if (!fp)
			CHECK(false, "[measured] exe byte check: %s could not be opened", exe);
		else
		{
			fseek(fp, 0, SEEK_END);
			g_exe.resize((size_t)ftell(fp));
			fseek(fp, 0, SEEK_SET);
			const size_t got = fread(g_exe.data(), 1, g_exe.size(), fp);
			fclose(fp);
			bool all = got == g_exe.size();
			for (const game::Signature *s : sg)
			{
				uint8_t b[16];
				const bool same = exe_bytes((uint32_t)s->va, b, 16) && !memcmp(b, s->bytes, 16);
				all &= same;
				if (!same)
					printf("    differs: 0x%08X %s\n", (unsigned)s->va, s->what);
			}
			CHECK(all, "[measured] the six 16-byte signatures equal the exe bytes (%s)", exe);
			float f[3] = {};
			const bool fl = exe_bytes(0x009E6A8C, (uint8_t *)&f[0], 4) && exe_bytes(0x009E664C, (uint8_t *)&f[1], 4) && exe_bytes(0x009EBA80, (uint8_t *)&f[2], 4);
			CHECK(fl && f[0] == game::kNoOverride && f[1] == game::kPickupTime && f[2] == ai::kKillDamage, "[measured] f32 0x9E6A8C = -1, 0x9E664C = 0.1, 0x9EBA80 = 100000");
			uint32_t refs[4] = {};
			const bool rf = exe_bytes(0x00733052, (uint8_t *)&refs[0], 4) && exe_bytes(0x008262A8, (uint8_t *)&refs[1], 4) && exe_bytes(0x008261B0, (uint8_t *)&refs[2], 4) &&
				exe_bytes(0x005A1DAF, (uint8_t *)&refs[3], 4);
			CHECK(rf && refs[0] == game::kEnemyReact && refs[1] == game::kLogFinisher && refs[2] == game::kLogCombo && refs[3] == game::kAchThrown,
				"[measured] each entry's registration dword holds the entry (0x733052, 0x8262A8, 0x8261B0, 0x5A1DAF)");
			uint8_t gb[11];
			const bool gok = exe_bytes(0x0047C4E7, gb, 11) && !memcmp(gb, "\x8B\x44\x24\x04\x8B\x0D\xBC\x9E\xC8\x00\x8B", 11);
			CHECK(gok, "[measured] ScriptClass_GetByIndex 0x47C4E7 reads the class table [0xC89EBC]");
		}
	}

	printf("RESULT ai_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
