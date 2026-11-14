// cam_test.cpp - 0.2.0-preview6: unit tests of src/cam.h (camera math and the pure decisions of the camera group).
// No game, no Wine specifics: plain math. Run by run_tests.sh.
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../src/cam.h"

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_ok; printf("  ok   : "); } else { ++g_fail; printf("  FAIL : "); } printf(__VA_ARGS__); printf("\n"); } while (0)

static float rnd(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }

static float mdiff(const cam::M3 &a, const cam::M3 &b)
{
	float d = 0;
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			d = fmaxf(d, fabsf(a.r[i][j] - b.r[i][j]));
	return d;
}

// an independent matrix -> quaternion (double precision, largest-component method), for comparison up to sign
static void ref_quat(const cam::M3 &m, double q[4])
{
	const double R00 = m.r[0][0], R01 = m.r[0][1], R02 = m.r[0][2], R10 = m.r[1][0], R11 = m.r[1][1], R12 = m.r[1][2], R20 = m.r[2][0], R21 = m.r[2][1], R22 = m.r[2][2];
	const double w2 = 0.25 * (1 + R00 + R11 + R22), x2 = 0.25 * (1 + R00 - R11 - R22), y2 = 0.25 * (1 - R00 + R11 - R22), z2 = 0.25 * (1 - R00 - R11 + R22);
	if (w2 >= x2 && w2 >= y2 && w2 >= z2)
	{
		const double w = sqrt(w2);
		q[3] = w, q[0] = (R21 - R12) / (4 * w), q[1] = (R02 - R20) / (4 * w), q[2] = (R10 - R01) / (4 * w);
	}
	else if (x2 >= y2 && x2 >= z2)
	{
		const double x = sqrt(x2);
		q[0] = x, q[3] = (R21 - R12) / (4 * x), q[1] = (R01 + R10) / (4 * x), q[2] = (R02 + R20) / (4 * x);
	}
	else if (y2 >= z2)
	{
		const double y = sqrt(y2);
		q[1] = y, q[3] = (R02 - R20) / (4 * y), q[0] = (R01 + R10) / (4 * y), q[2] = (R12 + R21) / (4 * y);
	}
	else
	{
		const double z = sqrt(z2);
		q[2] = z, q[3] = (R10 - R01) / (4 * z), q[0] = (R02 + R20) / (4 * z), q[1] = (R12 + R21) / (4 * z);
	}
}

int main()
{
	printf("==== cam_test (0.2.0-preview6 camera math, src/cam.h) ====\n");
	srand(12345);
	// 1) basis -> quaternion -> the engine's matrix gives the basis back
	{
		float worst = 0;
		int bad_rows = 0;
		for (int i = 0; i < 1000; ++i)
		{
			const float y = rnd(-cam::kPi, cam::kPi), p = rnd(-1.5f, 1.5f), r = rnd(-cam::kPi, cam::kPi);
			const cam::M3 b = cam::basis(y, p, r);
			bad_rows += !cam::rows_ok(b, 1e-4f);
			float q[4];
			cam::mat_to_quat(b, q);
			worst = fmaxf(worst, mdiff(cam::quat_to_mat(q), b));
		}
		CHECK(worst < 1e-5f && bad_rows == 0, "1000 random yaw / pitch / roll: quat_to_mat(mat_to_quat(basis)) == basis (worst %.2e), rows orthonormal", worst);
	}
	// 2) mat_to_quat (port of 0x41F602) equals an independent method up to sign, in all four branches
	{
		int bad = 0, branch[4] = {};
		for (int i = 0; i < 2000; ++i)
		{
			float q0[4] = { rnd(-1, 1), rnd(-1, 1), rnd(-1, 1), rnd(-1, 1) };
			if (i % 4 == 1) q0[0] *= 8; else if (i % 4 == 2) q0[1] *= 8; else if (i % 4 == 3) q0[2] *= 8; else q0[3] *= 8;
			const float n = sqrtf(q0[0] * q0[0] + q0[1] * q0[1] + q0[2] * q0[2] + q0[3] * q0[3]);
			for (float &c : q0) c /= n;
			const cam::M3 m = cam::quat_to_mat(q0);
			const float t = m.r[0][0] + m.r[1][1] + m.r[2][2];
			branch[t > 0 ? 0 : (m.r[0][0] > m.r[1][1] && m.r[0][0] > m.r[2][2]) ? 1 : m.r[2][2] < m.r[1][1] ? 2 : 3]++;
			float q[4];
			double r[4];
			cam::mat_to_quat(m, q);
			ref_quat(m, r);
			const double dp = q[0] * r[0] + q[1] * r[1] + q[2] * r[2] + q[3] * r[3];
			bad += fabs(fabs(dp) - 1.0) > 1e-4;
		}
		CHECK(bad == 0 && branch[0] && branch[1] && branch[2] && branch[3], "mat_to_quat == independent method up to sign (%d bad; branches w %d x %d y %d z %d)",
			bad, branch[0], branch[1], branch[2], branch[3]);
	}
	// 3) the 0x41F602 constants: identity -> (0,0,0,1); 180 degrees about Y -> (0,1,0,0)
	{
		cam::M3 id = cam::basis(0, 0, 0);
		float q[4];
		cam::mat_to_quat(id, q);
		CHECK(fabsf(q[3] - 1) < 1e-6f && fabsf(q[0]) + fabsf(q[1]) + fabsf(q[2]) < 1e-6f, "identity rows -> quaternion (0, 0, 0, 1)");
		const cam::M3 back = cam::basis(cam::kPi, 0, 0);
		cam::mat_to_quat(back, q);
		CHECK(fabsf(fabsf(q[1]) - 1) < 1e-5f, "heading pi (looking along -Z) -> quaternion (0, +-1, 0, 0) (y branch)");
	}
	// 4) yaw / pitch round trip; conventions
	{
		float worst = 0;
		for (int i = 0; i < 1000; ++i)
		{
			const float y = rnd(-3.1f, 3.1f), p = rnd(-1.5f, 1.5f);
			float y2, p2;
			cam::yaw_pitch_of(cam::basis(y, p, 0), y2, p2);
			worst = fmaxf(worst, fmaxf(fabsf(cam::wrap_pi(y2 - y)), fabsf(p2 - p)));
		}
		CHECK(worst < 1e-4f, "yaw_pitch_of(basis(y, p, 0)) == (y, p) (worst %.2e)", worst);
		CHECK(fabsf(cam::heading_of(1, 0) - cam::kPi / 2) < 1e-6f && fabsf(cam::heading_of(0, 1)) < 1e-6f, "heading of (1,0,0) = pi/2, of (0,0,1) = 0");
		const cam::M3 b = cam::basis(0, 0, 0);
		CHECK(b.r[0][0] == 1 && b.r[1][1] == 1 && b.r[2][2] == 1 && b.r[0][1] == 0 && b.r[2][0] == 0, "basis(0,0,0): right +X, up +Y, forward +Z");
		const cam::M3 u = cam::basis(0, 0.5f, 0);
		CHECK(u.r[2][1] > 0.47f && u.r[1][2] < 0, "positive pitch looks up (forward y > 0, up leans back)");
		const cam::M3 rr = cam::basis(cam::kPi / 2, 0, 0);
		CHECK(fabsf(rr.r[2][0] - 1) < 1e-6f && fabsf(rr.r[0][2] + 1) < 1e-6f, "yaw pi/2: forward +X, right -Z (turning right = heading up)");
		const cam::M3 rl = cam::basis(0, 0, 0.3f);
		CHECK(fabsf(rl.r[0][1] - sinf(0.3f)) < 1e-6f && fabsf(rl.r[1][0] + sinf(0.3f)) < 1e-6f, "roll rotates right / up about forward");
		// left-handed: right = up x forward
		const cam::M3 g = cam::basis(0.7f, -0.3f, 0);
		const cam::V3 c = cam::cross(cam::v3(g.r[1][0], g.r[1][1], g.r[1][2]), cam::v3(g.r[2][0], g.r[2][1], g.r[2][2]));
		CHECK(fabsf(c.x - g.r[0][0]) + fabsf(c.y - g.r[0][1]) + fabsf(c.z - g.r[0][2]) < 1e-5f, "right == up x forward (the game's UpdateWorldOrient 0x626A15)");
		const cam::M3 top = cam::basis(0.4f, 1.5707963f, 0);
		CHECK(cam::rows_ok(top, 1e-3f), "straight up: still an orthonormal basis");
	}
	// 5) wrap_pi edges
	CHECK(fabsf(cam::wrap_pi(cam::kPi) - cam::kPi) < 1e-6f && fabsf(cam::wrap_pi(-cam::kPi) - cam::kPi) < 1e-5f && fabsf(cam::wrap_pi(3 * cam::kPi) - cam::kPi) < 1e-5f &&
		cam::wrap_pi(0) == 0 && cam::wrap_pi(NAN) == 0 && fabsf(cam::wrap_pi(-0.5f) + 0.5f) < 1e-7f && fabsf(cam::wrap_pi(7.0f) - (7.0f - 2 * cam::kPi)) < 1e-5f,
		"wrap_pi: pi -> pi, -pi -> pi, 3pi -> pi, 0, NaN -> 0, -0.5, 7 -> 7 - 2pi");
	// 6) hand-back predicate
	{
		cam::GameState g = { true, 0, 0, false, 0, 50.0f };
		CHECK(cam::handback_reason(g) == nullptr, "hand-back: free play -> the add-on may write");
		struct Row { cam::GameState g; const char *want; };
		const Row rows[] = {
			{ { false, 0, 0, false, 0, 50 }, "cutscene camera" }, { { true, 5, 0, false, 0, 50 }, "finisher camera" },
			{ { true, 1, 0, false, 0, 50 }, "scripted look-at camera" }, { { true, 3, 0, false, 0, 50 }, "scripted look-at camera" },
			{ { true, 4, 0, false, 0, 50 }, "scripted camera" }, { { true, 6, 0, false, 0, 50 }, "versus camera" }, { { true, -1, 0, false, 0, 50 }, "no active camera" },
			{ { true, 0, 2, false, 0, 50 }, "ragdoll" }, { { true, 0, 3, false, 0, 50 }, "paired move / climb" }, { { true, 0, 4, false, 0, 50 }, "charge" },
			{ { true, 0, 1, true, 0, 50 }, "grappling hook" }, { { true, 0, 0, false, 1, 50 }, "the game holds the player" }, { { true, 0, 0, false, 0, 0 }, "hero down" },
		};
		int bad = 0;
		for (const Row &r : rows)
		{
			const char *w = cam::handback_reason(r.g);
			bad += !w || strcmp(w, r.want) != 0;
		}
		CHECK(bad == 0, "hand-back table: cutscene / finisher / look-at / scripted / versus / none / ragdoll / paired / charge / grapple / held / down (%d wrong)", bad);
		cam::Hysteresis h = {};
		const bool a = cam::hyst_step(h, true, 1000), b = cam::hyst_step(h, false, 1100), c2 = cam::hyst_step(h, false, 1350), d = cam::hyst_step(h, false, 1400),
			e = cam::hyst_step(h, true, 1500), f = cam::hyst_step(h, false, 1600);
		CHECK(a && b && c2 && !d && e && f, "hysteresis: hands back at once, resumes only after 0.3 s clear, a new reason restarts the wait");
	}
	// 7) distance bookkeeping
	{
		cam::DistEntry e = { 0x1234, 0, 0, false };
		float v = cam::dist_value(e, 4.0f, 1.5f);
		CHECK(v == 6.0f && e.orig == 4.0f, "distance: first write = orig x mul (4 x 1.5 = 6)");
		v = cam::dist_value(e, 6.0f, 2.0f);
		CHECK(v == 8.0f && e.orig == 4.0f, "distance: a slider change computes from orig (4 x 2 = 8), not from the value written (no compounding)");
		float back = 0;
		CHECK(cam::dist_restore(e, 8.0f, back) && back == 4.0f, "distance: off writes orig back while the value is still ours");
		CHECK(!cam::dist_restore(e, 7.5f, back), "distance: a value the game changed meanwhile is not restored");
		v = cam::dist_value(e, 5.0f, 2.0f);
		CHECK(v == 10.0f && e.orig == 5.0f, "distance: the game's new value becomes the new orig");
	}
	printf("RESULT cam_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
