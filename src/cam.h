// cam.h - Watchmen Menu 0.2.0-preview6, camera group: pure math and pure decisions (no game access, no Windows calls),
// so test_host/cam_test.cpp can check them on their own. Source: s20/research_camera.md sections 1.2, 2.4, 2.5, 3.6.
//
// Conventions of the engine [read from code]:
//   * left-handed; a node looks along its local +Z, +Y up, +X right;
//   * world matrix at node +0x58: 4x4 floats, row-major, ROWS 0 / 1 / 2 = right / up / forward, row 3 = position;
//   * quaternion (x, y, z, w); quaternion -> matrix is FUN_00422A16 (quat_to_mat below is a port of it), matrix ->
//     quaternion is FUN_0041F602 (mat_to_quat below is a port of it, branch for branch);
//   * heading h <-> direction (sin h, 0, cos h), h = atan2(x, z) (MathLib.ToHeading 0x7800C0 / ToDirection 0x780210).
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace cam {

static const float kPi = 3.14159265358979323846f;

struct V3 { float x, y, z; };
// rows: r[0] right, r[1] up, r[2] forward (the 3x3 part of the engine's world matrix)
struct M3 { float r[3][3]; };

static inline V3 v3(float x, float y, float z) { V3 v = { x, y, z }; return v; }
static inline V3 add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 mul(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float len(V3 a) { return sqrtf(dot(a, a)); }
static inline V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

// into (-pi, pi]; a non-finite angle gives 0
static inline float wrap_pi(float a)
{
	if (!isfinite(a))
		return 0.0f;
	const float tp = 2.0f * kPi;
	a = fmodf(a, tp);
	if (a <= -kPi)
		a += tp;
	else if (a > kPi)
		a -= tp;
	return a;
}

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// heading of a direction (y ignored): (sin h, 0, cos h) <-> h
static inline float heading_of(float x, float z) { return atan2f(x, z); }
static inline V3 heading_dir(float h) { return v3(sinf(h), 0.0f, cosf(h)); }

// forward vector for a heading (yaw) and a pitch (positive = looking up, +Y up)
static inline V3 fwd(float yaw, float pitch)
{
	const float cp = cosf(pitch);
	return v3(sinf(yaw) * cp, sinf(pitch), cosf(yaw) * cp);
}

// rows (right, up, forward) for yaw / pitch / roll; roll 0 is the game's own construction (UpdateWorldOrient 0x626A15:
// right = up x forward with up = +Y)
static inline M3 basis(float yaw, float pitch, float roll)
{
	const V3 f = fwd(yaw, pitch);
	V3 r0 = v3(f.z, 0.0f, -f.x);
	const float l = len(r0);
	if (fabsf(f.y) > 0.9999f || l < 1e-6f)
		r0 = v3(cosf(yaw), 0.0f, -sinf(yaw));
	else
		r0 = mul(r0, 1.0f / l);
	const V3 u0 = cross(f, r0);
	const float c = cosf(roll), s = sinf(roll);
	const V3 r = add(mul(r0, c), mul(u0, s));
	const V3 u = sub(mul(u0, c), mul(r0, s));
	M3 m;
	m.r[0][0] = r.x, m.r[0][1] = r.y, m.r[0][2] = r.z;
	m.r[1][0] = u.x, m.r[1][1] = u.y, m.r[1][2] = u.z;
	m.r[2][0] = f.x, m.r[2][1] = f.y, m.r[2][2] = f.z;
	return m;
}

// the 3x3 rows of an engine 4x4 world matrix (16 floats at node +0x58)
static inline M3 from_world(const float w[16])
{
	M3 m;
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			m.r[i][j] = w[4 * i + j];
	return m;
}

// port of FUN_00422A16 (quaternion -> matrix): m[0]=1-2(y2+z2) m[1]=2(xy-zw) m[2]=2(xz+wy) / m[4]=2(xy+zw)
// m[5]=1-2(x2+z2) m[6]=2(yz-wx) / m[8]=2(xz-wy) m[9]=2(yz+wx) m[10]=1-2(x2+y2)
static inline M3 quat_to_mat(const float q[4])
{
	const float x = q[0], y = q[1], z = q[2], w = q[3];
	M3 m;
	m.r[0][0] = 1.0f - 2.0f * (y * y + z * z), m.r[0][1] = 2.0f * (x * y - z * w), m.r[0][2] = 2.0f * (x * z + w * y);
	m.r[1][0] = 2.0f * (x * y + z * w), m.r[1][1] = 1.0f - 2.0f * (x * x + z * z), m.r[1][2] = 2.0f * (y * z - w * x);
	m.r[2][0] = 2.0f * (x * z - w * y), m.r[2][1] = 2.0f * (y * z + w * x), m.r[2][2] = 1.0f - 2.0f * (x * x + y * y);
	return m;
}

// port of FUN_0041F602 (matrix -> quaternion), branch for branch (constants 1.0 at 0xC3CC48 and 0.5 at 0x9E5DC8):
// the exact inverse of quat_to_mat for a rotation matrix
static inline void mat_to_quat(const M3 &R, float q[4])
{
	const float m0 = R.r[0][0], m1 = R.r[0][1], m2 = R.r[0][2], m4 = R.r[1][0], m5 = R.r[1][1], m6 = R.r[1][2];
	const float m8 = R.r[2][0], m9 = R.r[2][1], m10 = R.r[2][2];
	const float t = m10 + m0 + m5;
	if (t > 0.0f)
	{
		const float s = sqrtf(t + 1.0f), f = 0.5f / s;
		q[3] = s * 0.5f;
		q[0] = (m9 - m6) * f;
		q[1] = (m2 - m8) * f;
		q[2] = (m4 - m1) * f;
		return;
	}
	if (m0 > m5 && m0 > m10)
	{
		const float a = (m0 + 1.0f) - m5 - m10;
		const float s = a >= 0.0f ? sqrtf(a) : 0.0f, f = s != 0.0f ? 0.5f / s : 0.0f;
		q[0] = s * 0.5f;
		q[3] = (m9 - m6) * f;
		q[1] = (m4 + m1) * f;
		q[2] = (m8 + m2) * f;
		return;
	}
	if (m10 < m5)
	{
		const float a = (m5 + 1.0f) - m10 - m0;
		const float s = a >= 0.0f ? sqrtf(a) : 0.0f, f = s != 0.0f ? 0.5f / s : 0.0f;
		q[1] = s * 0.5f;
		q[3] = (m2 - m8) * f;
		q[2] = (m9 + m6) * f;
		q[0] = (m4 + m1) * f;
		return;
	}
	const float a = (m10 + 1.0f) - m0 - m5;
	const float s = a >= 0.0f ? sqrtf(a) : 0.0f, f = s != 0.0f ? 0.5f / s : 0.0f;
	q[2] = s * 0.5f;
	q[3] = (m4 - m1) * f;
	q[0] = (m8 + m2) * f;
	q[1] = (m9 + m6) * f;
}

// yaw (heading) and pitch of the forward row
static inline void yaw_pitch_of(const M3 &m, float &yaw, float &pitch)
{
	yaw = atan2f(m.r[2][0], m.r[2][2]);
	pitch = asinf(clampf(m.r[2][1], -1.0f, 1.0f));
}

// rows 0..2 unit length and orthogonal within tol (a sane camera matrix)
static inline bool rows_ok(const M3 &m, float tol = 1e-2f)
{
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			if (!isfinite(m.r[i][j]))
				return false;
	for (int i = 0; i < 3; ++i)
	{
		const V3 a = v3(m.r[i][0], m.r[i][1], m.r[i][2]);
		if (fabsf(dot(a, a) - 1.0f) > tol)
			return false;
		for (int j = i + 1; j < 3; ++j)
		{
			const V3 b = v3(m.r[j][0], m.r[j][1], m.r[j][2]);
			if (fabsf(dot(a, b)) > tol)
				return false;
		}
	}
	return true;
}

static inline bool quat_sane(const float q[4])
{
	for (int i = 0; i < 4; ++i)
		if (!isfinite(q[i]))
			return false;
	const float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	return n > 0.9f && n < 1.1f;
}

// ---------------------------------------------------------------- hand-back predicate (research 2.5), pure part
// The game keeps the camera (first person / FOV slider do not write) while any of these holds. Inputs are read by the caller.
struct GameState
{
	bool view_is_cc;        // (a) the view camera [[scene+0x294]] is the hero's CameraCtrl
	int active_type;        // (b) mirror of CameraEvaluator 0x627A54: -1 none, 0 character, 1 cinematic, 3 cinematic to character,
	                        //     4 character set pos, 5 finisher cuts, 6 versus
	int phys_state;         // (c) CharacterPhysics members +0x04 (0 on ground, 1 free fall, 2 ragdoll, 3 animation, 4 charge; -1 unknown)
	bool grappling;         // (d) command_is_in_state_grappling_hook answered 1
	int other_lock_keys;    // (e) PlayerCtrl +0x9C entries that are not the add-on's key
	float health;           // (f)
};
// returns nullptr when the add-on may write, else the reason shown / logged
static inline const char *handback_reason(const GameState &g)
{
	if (!g.view_is_cc)
		return "cutscene camera";
	if (g.active_type != 0)
		return g.active_type == 5 ? "finisher camera" : (g.active_type == 1 || g.active_type == 3) ? "scripted look-at camera" :
			g.active_type == 4 ? "scripted camera" : g.active_type == 6 ? "versus camera" : "no active camera";
	if (g.phys_state != 0 && g.phys_state != 1)
		return g.phys_state == 2 ? "ragdoll" : g.phys_state == 3 ? "paired move / climb" : g.phys_state == 4 ? "charge" : "physics state unknown";
	if (g.grappling)
		return "grappling hook";
	if (g.other_lock_keys > 0)
		return "the game holds the player";
	if (!(g.health > 0.0f))
		return "hero down";
	return nullptr;
}

// hysteresis: hand back at once, resume only after the reason has been clear for resume_ms
struct Hysteresis { bool handed; uint64_t clear_since; };
static inline bool hyst_step(Hysteresis &h, bool reason_now, uint64_t now_ms, uint64_t resume_ms = 300)
{
	if (reason_now)
	{
		h.handed = true;
		h.clear_since = 0;
		return true;
	}
	if (!h.handed)
		return false;
	if (!h.clear_since)
		h.clear_since = now_ms ? now_ms : 1;
	if (now_ms - h.clear_since >= resume_ms)
		h.handed = false;
	return h.handed;
}

// ---------------------------------------------------------------- distance slider bookkeeping (research 3.6), pure part
// One entry per CharacterCameraDBItem whose m_tdistance is set: the game's own value (orig) and the multiplier the add-on
// wrote last (applied; 0 = not written). Floats are compared bit-exactly: a value the game changed is never "restored".
struct DistEntry { uintptr_t item; float orig; float applied; bool seen; };
static inline bool same_bits(float a, float b) { return memcmp(&a, &b, 4) == 0; }
// cur = the item's value now. Returns the value to write for multiplier mul (and updates the entry).
static inline float dist_value(DistEntry &e, float cur, float mul)
{
	if (e.applied == 0.0f || !same_bits(cur, e.orig * e.applied))
		e.orig = cur; // new entry, or the game changed it: the current value is the game's own
	e.applied = mul;
	return e.orig * mul;
}
// on undo: write orig back only when the value is still exactly what the add-on wrote
static inline bool dist_restore(const DistEntry &e, float cur, float &out)
{
	if (e.applied == 0.0f || !same_bits(cur, e.orig * e.applied))
		return false;
	out = e.orig;
	return true;
}

} // namespace cam
