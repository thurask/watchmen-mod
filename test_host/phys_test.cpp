// phys_test.cpp - 0.2.0-preview6 physics group: unit tests of src/phys.h (stand trail, spot picking, stack targets, corpse kick, physics
// gun hold / drop rules, fly / noclip steps and flag bookkeeping, the bring-enemies candidate rule) and of the patch bytes in
// src/phys_sigs.h (they must decode to the instructions research_physics.md 2.2 / 3.2 names). No game: plain math. Run by run_tests.sh.
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <windows.h>
#include "../src/phys.h"
#include "../src/phys_sigs.h"

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_ok; printf("  ok   : "); } else { ++g_fail; printf("  FAIL : "); } printf(__VA_ARGS__); printf("\n"); } while (0)
static bool apx(float a, float b, float e = 1e-4f) { return fabsf(a - b) <= e; }
static bool apx3(const float *a, float x, float y, float z, float e = 1e-4f) { return apx(a[0], x, e) && apx(a[1], y, e) && apx(a[2], z, e); }

int main()
{
	printf("== phys.h: steadiness (the void rescue's rule)\n");
	{
		static phys::Hist h;
		phys::hist_clear(h);
		for (int i = 0; i <= 30; ++i)
		{
			const float p[3] = { 0.05f * i, 0.0f, 0.0f };
			phys::hist_push(h, 0.016f * i, p);
		}
		CHECK(phys::hist_steady(h), "walking 3 m/s on flat ground for 0.48 s: steady");
		phys::hist_clear(h);
		for (int i = 0; i <= 30; ++i)
		{
			const float p[3] = { 0.0f, -0.05f * i, 0.0f };
			phys::hist_push(h, 0.016f * i, p);
		}
		CHECK(!phys::hist_steady(h), "falling 3 m/s: not steady (|dy| over 0.3 s >= 0.3 m)");
		phys::hist_clear(h);
		for (int i = 0; i <= 30; ++i)
		{
			const float p[3] = { 0.25f * i, 0.0f, 0.0f };
			phys::hist_push(h, 0.016f * i, p);
		}
		CHECK(!phys::hist_steady(h), "moving 15.6 m/s horizontally: not steady (>= 12 m/s)");
		phys::hist_clear(h);
		const float p0[3] = { 0, 0, 0 };
		phys::hist_push(h, 0.0f, p0);
		phys::hist_push(h, 0.016f, p0);
		CHECK(!phys::hist_steady(h), "only 16 ms of history: not steady yet");
	}

	printf("== phys.h: stand trail (1.5 m spacing, 48 points, 120 s, same level)\n");
	{
		static phys::Trail t;
		phys::trail_clear(t);
		const float a[3] = { 0, 0, 0 }, b[3] = { 1.0f, 0, 0 }, c[3] = { 1.6f, 0, 0 };
		CHECK(phys::trail_push(t, a, 1.0f, 9) && t.n == 1, "first point stored");
		CHECK(!phys::trail_push(t, b, 2.0f, 9) && t.n == 1, "1.0 m from a stored point: refused");
		CHECK(phys::trail_push(t, c, 3.0f, 9) && t.n == 2, "1.6 m away: stored");
		CHECK(phys::trail_push(t, b, 3.5f, 8) && t.n == 3, "same spot in another level: stored (spacing is per level)");
		const float bad[3] = { NAN, 0, 0 };
		CHECK(!phys::trail_push(t, bad, 4.0f, 9), "a NaN position is never stored");
		phys::trail_clear(t);
		for (int i = 0; i < 60; ++i)
		{
			const float p[3] = { 2.0f * i, 0, 0 };
			phys::trail_push(t, p, (float)i, 9);
		}
		bool has0 = false, has59 = false;
		for (int k = 0; k < t.n; ++k)
			has0 |= t.pt[k].gt == 0.0f, has59 |= t.pt[k].gt == 59.0f;
		CHECK(t.n == phys::kTrail && !has0 && has59, "60 points: 48 kept, the oldest dropped first (newest kept)");
		const int removed = phys::trail_age(t, 140.5f); // points 12..59 are stored: 12..20 are older than 120 s
		CHECK(removed == 9 && t.n == 39, "age 120 s: the 9 points older than 120 s go (%d removed, %d left)", removed, t.n);
		CHECK(phys::trail_age(t, 10.0f) > 0, "game time went back (a reload): points 'from the future' go");
	}

	printf("== phys.h: spot picking (nearest first, 1.5 m from the hero and each other, level, KillNode + 2)\n");
	{
		static phys::Trail t;
		phys::trail_clear(t);
		const float pts[][3] = { { 1.0f, 0, 0 }, { 3.0f, 0, 0 }, { 5.0f, 0, 0 }, { 7.0f, 0, 0 }, { 0, 0, 4.0f }, { 2.0f, -9.0f, 0 }, { 9.0f, 0, 0 } };
		for (int i = 0; i < 7; ++i)
			phys::trail_push(t, pts[i], (float)i, i == 6 ? 8 : 9);
		const float hero[3] = { 0, 0, 0 };
		float out[8][3];
		int n = phys::pick_spots(t, hero, 9, true, -10.0f, 8, out);
		CHECK(n == 4 && apx3(out[0], 3, 0, 0) && apx3(out[1], 0, 0, 4) && apx3(out[2], 5, 0, 0) && apx3(out[3], 7, 0, 0),
			"4 spots, nearest first: (3,0,0), (0,0,4), (5,0,0), (7,0,0); 1 m from the hero skipped, 1 m above the KillNode skipped, other level skipped (%d)", n);
		n = phys::pick_spots(t, hero, 9, true, -10.0f, 2, out);
		CHECK(n == 2, "want 2: 2 given");
		n = phys::pick_spots(t, hero, 9, false, 0.0f, 8, out);
		CHECK(n == 5, "no KillNode known: the low point counts too (%d)", n);
		bool apart = true;
		for (int i = 0; i < n; ++i)
			for (int j = i + 1; j < n; ++j)
				apart &= phys::dist3(out[i], out[j]) >= 1.5f;
		CHECK(apart, "every pair of spots at least 1.5 m apart");
		float s[3];
		CHECK(phys::stack_spot(t, hero, 9, true, -10.0f, s) && apx3(s, 3, 0, 0), "stack spot: the point closest to 2.5 m from the hero (3 m away)");
		phys::trail_clear(t);
		CHECK(!phys::stack_spot(t, hero, 9, true, -10.0f, s) && phys::pick_spots(t, hero, 9, true, -10.0f, 4, out) == 0, "empty trail: no spot");
	}

	printf("== phys.h: stack targets and body offsets\n");
	{
		const float spot[3] = { 10.0f, 2.0f, -3.0f };
		uint32_t seed = 42;
		bool ok = true;
		for (int k = 0; k < 6; ++k)
		{
			float T[3];
			phys::stack_target(spot, 0, k, seed, T);
			ok &= apx(T[1], 2.0f + 0.5f + 0.45f * k) && fabsf(T[0] - 10.0f) <= 0.15f && fabsf(T[2] + 3.0f) <= 0.15f;
		}
		CHECK(ok, "stack heights 0.5 + 0.45 k above the spot, jitter within +-0.15 m");
		// "Bring enemies": the count the hook asks pick_spots for never exceeds its spot array, whatever bring_max reaches it
		CHECK(phys::kBringMax == 24 && phys::bring_count(100, 12) == 12 && phys::bring_count(5, 12) == 5 && phys::bring_count(100, 24) == 24,
			"bring count: min(candidates, setting), 24 at most");
		CHECK(phys::bring_count(100, 64) == 24 && phys::bring_count(512, 1000) == 24 && phys::bring_count(30, 25) == 24 &&
			phys::bring_count(0, 64) == 0 && phys::bring_count(-3, 12) == 0 && phys::bring_count(10, -1) == 0,
			"bring count: an unclamped setting (25, 64, 1000) is cut to the 24-entry spot array; no negative count");
		// columns under a ceiling, rings of 6 r columns r metres out
		CHECK(phys::stack_capacity(0.0f) == 24 && phys::stack_capacity(NAN) == 24 && phys::stack_capacity(100.0f) == 24 && phys::stack_capacity(1.3f) == 1 &&
			phys::stack_capacity(0.4f) == 1 && phys::stack_capacity(4.0f) == 7 && 0.5f + 0.45f * 6 <= 4.0f - 0.5f,
			"preview27: column capacity: 24 without a ceiling; with one 4 m up, 7 (top body 3.2 m, 0.8 m under it); at least 1");
		float dx, dz, dx7, dz7;
		phys::stack_column_xz(0, dx, dz);
		bool ring = apx(dx, 0.0f) && apx(dz, 0.0f);
		for (int c = 1; c <= 18; ++c)
		{
			phys::stack_column_xz(c, dx, dz);
			ring &= apx(sqrtf(dx * dx + dz * dz), c <= 6 ? 1.0f : 2.0f);
		}
		phys::stack_column_xz(7, dx7, dz7); phys::stack_column_xz(19, dx, dz);
		CHECK(ring && apx(dx7, 2.0f) && apx(sqrtf(dx * dx + dz * dz), 3.0f), "preview27: column places: the spot, then 6 on a 1 m ring, 12 on 2 m, 18 on 3 m");
		{
			float T[3];
			uint32_t sd = 7;
			phys::stack_target(spot, 1, 0, sd, T);
			CHECK(apx(T[1], 2.5f) && fabsf(T[0] - 11.0f) <= 0.15f && fabsf(T[2] + 3.0f) <= 0.15f, "preview27: column 1 starts at the bottom, 1 m out");
		}
		const float c[3] = { 1, 1, 1 }, T[3] = { 5, -20, 5 };
		float off[3];
		phys::move_offset(c, T, true, -12.0f, off);
		CHECK(apx3(off, 4, -12, 4), "target below KillNode + 1 is raised to it (-11): offset (4, -12, 4)");
		phys::move_offset(c, T, false, 0.0f, off);
		CHECK(apx3(off, 4, -21, 4), "no KillNode known: the target as given");
		const float bodies[3][3] = { { 0, 0, 0 }, { 2, 0, 0 }, { 1, 3, 0 } };
		float cen[3];
		phys::centroid(bodies, 3, cen);
		CHECK(apx3(cen, 1, 1, 0), "centroid of three bodies");
	}

	printf("== phys.h: corpse kick (0.55 m radius, +-1.05 m band, strength)\n");
	{
		const float cap[3] = { 0, 1, 0 }, v[3] = { 3, 0, 0 };
		float out[3];
		const float b1[3] = { 0.3f, 1.2f, 0 };
		CHECK(phys::kick_vec(cap, v, b1, 1.0f, out) && apx3(out, 4.0f, 1.4f, 0.0f), "body ahead while walking 3 m/s: (n * 4, 0.35 * 4) = (4, 1.4, 0)");
		const float b2[3] = { -0.3f, 1.0f, 0 };
		CHECK(phys::kick_vec(cap, v, b2, 2.0f, out) && apx3(out, -2.0f, 0.7f, 0.0f), "body behind: no speed bonus, strength x2: (-2, 0.7, 0)");
		const float b3[3] = { 0.6f, 1.0f, 0 }, b4[3] = { 0.1f, 2.2f, 0 }, b5[3] = { 0.1f, -0.1f, 0 };
		CHECK(!phys::kick_vec(cap, v, b3, 1.0f, out) && !phys::kick_vec(cap, v, b4, 1.0f, out) && !phys::kick_vec(cap, v, b5, 1.0f, out),
			"outside the band: 0.6 m away, 1.2 m above, 1.1 m below - no kick");
		const float fast[3] = { 20, 0, 0 };
		CHECK(phys::kick_vec(cap, fast, b1, 1.0f, out) && apx(out[0], 9.0f), "speed bonus capped: at most 9 x strength");
		const float on_axis[3] = { 0, 1.5f, 0 };
		CHECK(phys::kick_vec(cap, v, on_axis, 1.0f, out) && apx3(out, 4.0f, 1.4f, 0.0f), "body right on the axis: pushed along the walking direction");
		const float still[3] = { 0, 0, 0 }, slow[3] = { 0.3f, 0, 0.3f };
		CHECK(!phys::kick_vec(cap, still, b1, 1.0f, out) && !phys::kick_vec(cap, slow, b1, 1.0f, out) && !phys::kick_vec(cap, still, on_axis, 1.0f, out),
			"build 8 (B7): a standing hero (0 or 0.42 m/s) kicks nothing, not even the body under his feet");
	}

	printf("== phys.h: physics gun (forward from V, hold velocity, auto-drop)\n");
	{
		float V[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }, F[3];
		CHECK(phys::view_forward(V, F) && apx3(F, 0, 0, 1), "identity view: forward +z (third column)");
		const float yaw = 0.5f;
		float V2[16] = { cosf(yaw), 0, sinf(yaw), 0, 0, 1, 0, 0, -sinf(yaw), 0, cosf(yaw), 0, 0, 0, 0, 1 };
		CHECK(phys::view_forward(V2, F) && apx3(F, sinf(yaw), 0, cosf(yaw)), "view turned 0.5 rad: forward (sin, 0, cos)");
		float Vbad[16] = {};
		CHECK(!phys::view_forward(Vbad, F), "zero matrix: no forward");
		CHECK(phys::hold_clamp(0.5f) == 1.5f && phys::hold_clamp(20.0f) == 8.0f && phys::hold_clamp(3.0f) == 3.0f && phys::hold_clamp(NAN) == 1.5f, "hold 1.5 .. 8 m");
		const float C[3] = { 0, 0, 0 }, Fz[3] = { 0, 0, 1 }, p[3] = { 0, 0, 2 };
		float u[3];
		float d = phys::gun_hold_vel(C, Fz, 3.0f, p, u);
		CHECK(apx(d, 1.0f) && apx3(u, 0, 0, 12.0f), "1 m short of the hold point: 12 m/s towards it");
		const float pf[3] = { 0, 0, 13 };
		d = phys::gun_hold_vel(C, Fz, 3.0f, pf, u);
		CHECK(apx(d, 10.0f) && apx3(u, 0, 0, -25.0f), "10 m off: clamped to 25 m/s");
		CHECK(!phys::gun_drop_why(0.4f, 29.0f) && phys::gun_drop_why(0.5f, 1.0f) && phys::gun_drop_why(0.0f, 30.0f), "auto-drop after 0.5 s far or 30 s held");
	}
	printf("  -- bring / stack / kick order (preview22)\n");
	{
		float d[5] = { 3.0f, 9.0f, -1.0f, 9.0f, 1.0f };
		uintptr_t e[5] = { 10, 11, 12, 13, 14 };
		phys::sort_by_key(d, e, 5, true);
		CHECK(e[0] == 11 && e[1] == 13 && e[2] == 10 && e[3] == 14 && e[4] == 12, "farthest first (bring / stack), ties keep their order, unreadable (-1) last");
		float d2[4] = { 5.0f, 1e9f, 2.0f, 0.5f };
		uintptr_t e2[4] = { 1, 2, 3, 4 };
		phys::sort_by_key(d2, e2, 4, false);
		CHECK(e2[0] == 4 && e2[1] == 3 && e2[2] == 1 && e2[3] == 2, "nearest first (kick), unreadable (1e9) last");
	}
	printf("  -- physics gun turning (preview22)\n");
	{
		auto near3 = [](const float *a, float x, float y, float z) { return fabsf(a[0] - x) < 1e-4f && fabsf(a[1] - y) < 1e-4f && fabsf(a[2] - z) < 1e-4f; };
		float q[4], v[3], o[3];
		const float Y[3] = { 0, 1, 0 }, X[3] = { 1, 0, 0 };
		phys::q_axis(Y, 1.5707963f, q);
		const float vx[3] = { 1, 0, 0 };
		phys::q_rot(q, vx, o);
		CHECK(near3(o, 0, 0, -1), "q_rot: +x turned 90 degrees about +y is -z (right-handed)");
		float q2[4], qq[4];
		phys::q_axis(X, 1.5707963f, q2);
		phys::q_mul(q2, q, qq);
		const float vz[3] = { 0, 0, 1 };
		float t1[3], t2[3];
		phys::q_rot(q, vz, t1);
		phys::q_rot(q2, t1, t2);
		phys::q_rot(qq, vz, o);
		CHECK(near3(o, t2[0], t2[1], t2[2]), "q_mul(b, a) turns by a first, then b");
		float rv[3];
		const float id[4] = { 0, 0, 0, 1 };
		phys::q_error(q, id, rv);
		CHECK(near3(rv, 0, 1.5707963f, 0), "q_error: identity -> 90 degrees about y is (0, pi/2, 0)");
		const float qn[4] = { -q[0], -q[1], -q[2], -q[3] };
		phys::q_error(qn, id, rv);
		CHECK(near3(rv, 0, 1.5707963f, 0), "q_error takes the short way (q and -q are the same turn)");
		phys::gun_turn_rate(q, id, v);
		CHECK(near3(v, 0, 8.0f, 0), "gun_turn_rate: 90 degrees x 10 /s capped to 8 rad/s");
		// camera looking along +z (right +x, up +y), and the same camera looking along -z (right -x): the signs follow the camera
		for (int k = 0; k < 2; ++k)
		{
			const float sgn = k ? -1.0f : 1.0f, F[3] = { 0, 0, sgn }, Rt[3] = { sgn, 0, 0 }, Up[3] = { 0, 1, 0 }, back[3] = { 0, 0, -sgn }, top[3] = { 0, 1, 0 };
			float r[4], d[3];
			phys::gun_turn_quat(F, Rt, Up, 0.1f, 0, 0, r);
			phys::q_rot(r, back, d);
			const bool yaw_ok = (d[0] - back[0]) * Rt[0] > 0.0f;
			phys::gun_turn_quat(F, Rt, Up, 0, 0.1f, 0, r);
			phys::q_rot(r, back, d);
			const bool pitch_ok = d[1] > 0.0f;
			phys::gun_turn_quat(F, Rt, Up, 0, 0, 0.1f, r);
			phys::q_rot(r, top, d);
			const bool roll_ok = (d[0] - top[0]) * Rt[0] > 0.0f;
			CHECK(yaw_ok && pitch_ok && roll_ok, "gun_turn_quat (camera %s): + yaw moves the near side right, + pitch moves it up, + roll moves the top right",
				k ? "along -z" : "along +z");
		}
	}

	printf("== phys.h: noclip / fly\n");
	{
		const float F[3] = { 0, -0.5f, 1 };
		float d[3];
		phys::fly_dir(F, phys::FK_W, d);
		CHECK(apx3(d, 0, 0, 1), "W: forward flattened to the ground");
		phys::fly_dir(F, phys::FK_D, d);
		CHECK(apx3(d, 1, 0, 0), "D: right (+x when looking along +z)");
		phys::fly_dir(F, phys::FK_W | phys::FK_UP, d);
		CHECK(apx3(d, 0, 0.70710678f, 0.70710678f), "W + up: normalised diagonal");
		phys::fly_dir(F, phys::FK_W | phys::FK_S, d);
		CHECK(apx3(d, 0, 0, 0), "W + S: no motion");
		float p[3] = { 0, 0, 0 };
		const float vel[3] = { 0, -8, 0 };
		phys::fly_step(p, vel, 0.5f, true, -0.5f);
		CHECK(apx3(p, 0, 1.0f, 0), "dt clamped to 0.1 s and never below KillNode + 1.5 (-0.5 + 1.5 = 1.0)");
		float p2[3] = { 0, 10, 0 };
		phys::fly_step(p2, vel, 0.05f, false, 0.0f);
		CHECK(apx3(p2, 0, 9.6f, 0), "8 m/s down for 0.05 s: -0.4 m");
		phys::FlySave s = { false, 0x8, false };
		CHECK(phys::fly_body_raise(0, s) == (0x1u | (0x7Eu & ~0x8u)) && phys::fly_actor_raise(0, s), "noclip: gravity + the five frozen bits not yet set + collision off");
		s = { true, 0x7E, true };
		CHECK(phys::fly_body_raise(0, s) == 0 && !phys::fly_actor_raise(0, s), "flags already set by the game: nothing raised (so nothing cleared later)");
		s = { false, 0, false };
		CHECK(phys::fly_body_raise(1, s) == 0x1 && !phys::fly_actor_raise(1, s), "fly mode: only gravity off, collision stays");
	}

	printf("== phys.h: bring enemies candidate rule\n");
	{
		phys::Cand c = { true, false, false, true, false, false, true, 10.0f };
		CHECK(phys::cand_why(c, true) == phys::CW_OK, "fighting enemy 10 m away: brought");
		phys::Cand b = c; b.boss = true;
		CHECK(phys::cand_why(b, true) == phys::CW_BOSS, "boss: skipped (counted)");
		phys::Cand n = c; n.dist = 3.0f;
		CHECK(phys::cand_why(n, true) == phys::CW_NEAR, "3 m away: left where it is");
		phys::Cand f = c; f.fighting = false;
		CHECK(phys::cand_why(f, true) == phys::CW_NOT_FIGHTING && phys::cand_why(f, false) == phys::CW_OK, "not fighting: only with 'only enemies already fighting' off");
		phys::Cand x = c; x.busy = true;
		CHECK(phys::cand_why(x, true) == phys::CW_BUSY, "busy (ragdoll, animation, grappling): skipped");
		phys::Cand p = c; p.playable = true;
		phys::Cand d = c; d.alive = false;
		phys::Cand h = c; h.placeholder = true;
		CHECK(phys::cand_why(p, true) == phys::CW_IGNORE && phys::cand_why(d, true) == phys::CW_IGNORE && phys::cand_why(h, true) == phys::CW_IGNORE,
			"partner / dead / placeholder: never touched");
	}

	printf("== phys_sigs.h: the patch bytes are the instructions research 2.2 / 3.2 names\n");
	{
		CHECK(game::kWorldGroups == 0x21u && !(game::kWorldGroups & ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 10))) &&
			(game::kWorldGroups & 39u) == game::kWorldGroups,
			"noclip wall test: groups 0 (world) and 5 (dynamic world), inside the capsule's own mask 39, no capsule / ragdoll / corpse group");
		CHECK(game::kSigDeadRest.bytes[14] == 0x7B && game::kSigDeadRest.bytes[15] == 0x0C && game::kSigDeadRest.va + 14 == game::kPatchDeadRest &&
			!memcmp(game::kOrigDeadRest, game::kSigDeadRest.bytes + 14, 2), "PR1: 'jnp +0x0C' at 0x6BB814 is inside the rest signature");
		CHECK(game::kSigDeadLod.va + 9 == game::kPatchDeadLod && !memcmp(game::kOrigDeadLod, game::kSigDeadLod.bytes + 9, 2) &&
			!memcmp(game::kSigDeadLod.bytes + 2, game::kOrigDeadRest, 2), "PR3: 'jne +5' at 0x6BB81B; the LOD signature also covers PR1's bytes");
		CHECK(game::kSigDeadUber.va + 6 == game::kPatchDeadUber && !memcmp(game::kOrigDeadUber, game::kSigDeadUber.bytes + 6, 6) &&
			game::kOrigDeadUber[0] == 0xD8 && game::kOrigDeadUber[1] == 0x25, "PR2: 'fsub dword [0xE14304]' (D8 25 04 43 E1 00) at 0x6BB843");
		int32_t rel_je = 0, rel_jmp = 0;
		memcpy(&rel_je, game::kOrigCharDeactivate + 2, 4);
		memcpy(&rel_jmp, game::kPatchedCharDeactivate + 1, 4);
		const uint32_t t_je = (uint32_t)game::kPatchCharDeactivate + 6 + (uint32_t)rel_je, t_jmp = (uint32_t)game::kPatchCharDeactivate + 5 + (uint32_t)rel_jmp;
		CHECK(t_je == 0x0068F31D && t_jmp == 0x0068F31D && game::kPatchedCharDeactivate[5] == 0x90 && game::kSigCharDeactivate.va + 4 == game::kPatchCharDeactivate,
			"DA: 'je 0x68F31D' -> 'jmp 0x68F31D' + nop (both targets 0x%08X / 0x%08X)", t_je, t_jmp);
		CHECK(game::kGunGroups == ((1u << 3) | (1u << 5) | (1u << 10) | 0xFFF00000u), "gun groups: 3, 5, 10 and 20-31 = 0xFFF00428");
		bool sorted = true;
		for (int i = 1; i < 18; ++i)
			sorted &= game::kPxActorRva[i].off > game::kPxActorRva[i - 1].off;
		CHECK(sorted && game::kPxActorRva[17].off == 0x16C && game::kPxSceneRva[5].off == 0x22C, "PhysX table: 18 actor slots in vtable order, 6 scene slots");
	}

	printf("RESULT phys_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
