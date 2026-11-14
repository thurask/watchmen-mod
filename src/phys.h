// phys.h - Watchmen Menu 0.2.0-preview6, physics group: the pure parts (no game memory, no OS calls), so test_host/phys_test.cpp
// can check every rule on its own. Source: s20/research_physics.md (sections 4 to 8). Nothing here has run in the game yet.
//
//   * stand trail: spots where the hero himself stood (grounded by the void rescue's "steady" rule), at least 1.5 m apart,
//     at most 120 s old; every character template has the same 0.8 x 2.0 capsule [measured, s19], so such a spot is a valid
//     standing spot for an enemy too [inferred] (bring enemies / bring bodies use it, no raycast needed);
//   * spot picking (nearest first, 1.5 m from the hero and from each other, same level, 2 m above the KillNode);
//   * stack targets, the corpse-kick velocity change, the physics-gun hold velocity, fly / noclip steps and flag bookkeeping,
//     the bring-enemies candidate rule.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace phys {

static inline float dist3(const float a[3], const float b[3])
{
	const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
	return sqrtf(x * x + y * y + z * z);
}
static inline float distxz(const float a[3], const float b[3])
{
	const float x = a[0] - b[0], z = a[2] - b[2];
	return sqrtf(x * x + z * z);
}
static inline bool finite3(const float v[3], float lim = 1.0e5f)
{
	for (int i = 0; i < 3; ++i)
		if (!isfinite(v[i]) || v[i] <= -lim || v[i] >= lim)
			return false;
	return true;
}
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// ------------------------------------------------------------------ steadiness (the void rescue's rule, level.cpp void_step)
// one entry per frame; "steady" = over the last 0.3 s of game time the height changed by less than 0.3 m and the horizontal
// speed stayed under 12 m/s (the caller adds: physics state 0 and above the KillNode)
constexpr int kHist = 128;
struct Hist
{
	float gt[kHist];
	float p[kHist][3];
	int n, i;
};
static inline void hist_clear(Hist &h) { h.n = h.i = 0; }
static inline void hist_push(Hist &h, float gt, const float p[3])
{
	h.gt[h.i] = gt;
	memcpy(h.p[h.i], p, 12);
	h.i = (h.i + 1) % kHist;
	if (h.n < kHist)
		++h.n;
}
static inline bool hist_steady(const Hist &h, float win = 0.3f)
{
	if (h.n < 2)
		return false;
	const int last = (h.i + kHist - 1) % kHist;
	const float gt = h.gt[last];
	const float *p = nullptr;
	float dt = 0.0f;
	for (int k = 1; k < h.n; ++k)
	{
		const int j = (h.i - 1 - k + 2 * kHist) % kHist;
		if (gt - h.gt[j] > win + 0.2f)
			break;
		p = h.p[j], dt = gt - h.gt[j];
		if (dt >= win)
			break;
	}
	if (!p || !(dt > 0.0f) || dt < win * 0.5f)
		return false;
	const float *c = h.p[last];
	const float dy = fabsf(c[1] - p[1]);
	const float hs = distxz(c, p) / dt;
	return dy < 0.3f && hs < 12.0f;
}

// ------------------------------------------------------------------ stand trail
constexpr int kTrail = 48;
constexpr float kTrailSpacing = 1.5f, kTrailMaxAge = 120.0f;
struct TrailPt
{
	float p[3];
	float gt;
	int32_t scene;
};
struct Trail
{
	TrailPt pt[kTrail];
	int n;
};
static inline void trail_clear(Trail &t) { t.n = 0; }
// drops points older than max_age (game time) and points from the future (the game time went back: a reload); returns the count
static inline int trail_age(Trail &t, float gt, float max_age = kTrailMaxAge)
{
	int removed = 0;
	for (int k = 0; k < t.n;)
		if (gt - t.pt[k].gt > max_age || t.pt[k].gt > gt + 0.5f)
			t.pt[k] = t.pt[--t.n], ++removed;
		else
			++k;
	return removed;
}
// adds p when it is at least 'spacing' from every stored point; a full trail drops its oldest point first
static inline bool trail_push(Trail &t, const float p[3], float gt, int32_t scene, float spacing = kTrailSpacing)
{
	if (!finite3(p))
		return false;
	for (int k = 0; k < t.n; ++k)
		if (t.pt[k].scene == scene && dist3(t.pt[k].p, p) < spacing)
			return false;
	if (t.n >= kTrail)
	{
		int old = 0;
		for (int k = 1; k < t.n; ++k)
			if (t.pt[k].gt < t.pt[old].gt)
				old = k;
		t.pt[old] = t.pt[--t.n];
	}
	TrailPt &q = t.pt[t.n++];
	memcpy(q.p, p, 12);
	q.gt = gt;
	q.scene = scene;
	return true;
}
static inline bool spot_ok(const TrailPt &q, int32_t scene, bool kill_ok, float kill_y)
{
	return q.scene == scene && finite3(q.p) && (!kill_ok || q.p[1] > kill_y + 2.0f);
}
// "Bring enemies": one press moves at most kBringMax bodies (the spot array and the result table hold that many); the setting is
// clamped to it in the present phase too, but the hook bounds its own array, whatever reaches it
constexpr int kBringMax = 24;
static inline int bring_count(int candidates, int bring_max)
{
	const int n = candidates < bring_max ? candidates : bring_max;
	return n < 0 ? 0 : n > kBringMax ? kBringMax : n;
}
// up to 'want' spots: trail points nearest to 'from' first, none within min_from of it or within min_between of a spot already
// chosen, same level, more than 2 m above the KillNode. Returns how many were written to out.
static inline int pick_spots(const Trail &t, const float from[3], int32_t scene, bool kill_ok, float kill_y, int want, float (*out)[3],
	float min_from = 1.5f, float min_between = 1.5f)
{
	int idx[kTrail], n = 0;
	for (int k = 0; k < t.n; ++k)
		if (spot_ok(t.pt[k], scene, kill_ok, kill_y) && dist3(t.pt[k].p, from) >= min_from)
			idx[n++] = k;
	for (int a = 1; a < n; ++a) // insertion sort by distance (48 at most)
	{
		const int v = idx[a];
		const float dv = dist3(t.pt[v].p, from);
		int b = a - 1;
		while (b >= 0 && dist3(t.pt[idx[b]].p, from) > dv)
			idx[b + 1] = idx[b], --b;
		idx[b + 1] = v;
	}
	int got = 0;
	for (int a = 0; a < n && got < want; ++a)
	{
		const float *p = t.pt[idx[a]].p;
		bool clear = true;
		for (int g = 0; g < got && clear; ++g)
			clear = dist3(out[g], p) >= min_between;
		if (clear)
			memcpy(out[got++], p, 12);
	}
	return got;
}
// the stack spot: the trail point whose distance to the hero is closest to 2.5 m (at least 1 m away)
static inline bool stack_spot(const Trail &t, const float hero[3], int32_t scene, bool kill_ok, float kill_y, float out[3])
{
	int best = -1;
	float bd = 0.0f;
	for (int k = 0; k < t.n; ++k)
	{
		if (!spot_ok(t.pt[k], scene, kill_ok, kill_y))
			continue;
		const float d = dist3(t.pt[k].p, hero);
		if (d < 1.0f)
			continue;
		const float e = fabsf(d - 2.5f);
		if (best < 0 || e < bd)
			best = k, bd = e;
	}
	if (best < 0)
		return false;
	memcpy(out, t.pt[best].p, 12);
	return true;
}
// [-1, 1) from a small LCG (Numerical Recipes constants)
static inline float lcg_unit(uint32_t &s)
{
	s = s * 1664525u + 1013904223u;
	return (float)(s >> 8) / 8388608.0f - 1.0f;
}
// stack target of body j of column col: the column's place + (jitter +-0.15, 0.5 + 0.45 j, jitter +-0.15).
// 0.2.0-preview27: one press moves up to kBodiesPerPress bodies (was 24, all in one column); a column takes at most kStackColumn and
// no more than fit under the ceiling above its place (stack_capacity; in-game: bodies dropped into a library ceiling); the next
// column goes on a ring around the spot (stack_column_xz), so a large stack is a wider pile
constexpr int kStackColumn = 24, kBodiesPerPress = 64;
// bodies one column takes with `room` m between the spot and the ceiling above it (room <= 0 or NaN: no ceiling found): the top one
// at least 0.5 m under the ceiling (0.5 + 0.45 j <= room - 0.5), at least 1
static inline int stack_capacity(float room)
{
	if (!(room > 0.0f))
		return kStackColumn;
	const int n = (int)floorf((room - 1.0f) / 0.45f) + 1;
	return n < 1 ? 1 : n > kStackColumn ? kStackColumn : n;
}
// column col's place relative to the spot: 0 the spot itself; ring r (1, 2, ...) holds 6 r columns r metres out, evenly spaced
static inline void stack_column_xz(int col, float &dx, float &dz)
{
	dx = dz = 0.0f;
	if (col <= 0)
		return;
	int r = 1, first = 1;
	while (col >= first + 6 * r)
		first += 6 * r, ++r;
	const float a = 6.2831853f * (float)(col - first) / (float)(6 * r);
	dx = (float)r * cosf(a), dz = (float)r * sinf(a);
}
static inline void stack_target(const float spot[3], int col, int j, uint32_t &seed, float out[3])
{
	float dx, dz;
	stack_column_xz(col, dx, dz);
	out[0] = spot[0] + dx + 0.15f * lcg_unit(seed);
	out[1] = spot[1] + 0.5f + 0.45f * (float)j;
	out[2] = spot[2] + dz + 0.15f * lcg_unit(seed);
}
// one offset for every body of a corpse: centroid c -> target T (T never below floor + 1 when the floor is known)
static inline void move_offset(const float c[3], const float T[3], bool floor_ok, float floor_y, float off[3])
{
	float t1 = T[1];
	if (floor_ok && t1 < floor_y + 1.0f)
		t1 = floor_y + 1.0f;
	off[0] = T[0] - c[0];
	off[1] = t1 - c[1];
	off[2] = T[2] - c[2];
}
static inline void centroid(const float (*p)[3], int n, float c[3])
{
	c[0] = c[1] = c[2] = 0.0f;
	for (int i = 0; i < n; ++i)
		c[0] += p[i][0], c[1] += p[i][1], c[2] += p[i][2];
	if (n > 0)
		c[0] /= (float)n, c[1] /= (float)n, c[2] /= (float)n;
}

// ------------------------------------------------------------------ corpse kick (research 6.2)
constexpr float kKickRadius = 0.55f, kKickBand = 1.05f, kKickRate = 0.15f;
constexpr float kKickMinSpeed = 0.5f; // build 8 (review B7): horizontal capsule speed below which no kick happens
// velocity change (NX_VELOCITY_CHANGE) for a body near the capsule; false when the body is outside the band
static inline bool kick_vec(const float cap[3], const float capv[3], const float body[3], float strength, float out[3])
{
	const float dx = body[0] - cap[0], dy = body[1] - cap[1], dz = body[2] - cap[2];
	const float dh = sqrtf(dx * dx + dz * dz);
	if (!(dh < kKickRadius) || !(dy > -kKickBand) || !(dy < kKickBand))
		return false;
	const float m = dh > 1.0e-3f ? dh : 1.0e-3f;
	float nx = dx / m, nz = dz / m;
	if (dh <= 1.0e-3f) // right on the axis: push along the capsule's own horizontal motion, else +x
	{
		const float vh = sqrtf(capv[0] * capv[0] + capv[2] * capv[2]);
		nx = vh > 1.0e-3f ? capv[0] / vh : 1.0f;
		nz = vh > 1.0e-3f ? capv[2] / vh : 0.0f;
	}
	// build 8 (review B7): a hero who stands still (or only turns) kicks nothing: the body under or beside him used to be nudged
	// 6-7 times a second until it left the radius
	if (!(capv[0] * capv[0] + capv[2] * capv[2] >= kKickMinSpeed * kKickMinSpeed))
		return false;
	const float along = capv[0] * nx + capv[2] * nz;
	const float s = clampf((along > 0.0f ? along : 0.0f) + 1.0f, 1.0f, 9.0f) * strength;
	out[0] = nx * s;
	out[1] = 0.35f * s;
	out[2] = nz * s;
	return true;
}

// ------------------------------------------------------------------ physics gun (research 7)
constexpr float kGunHoldMin = 1.5f, kGunHoldMax = 8.0f, kGunGain = 12.0f, kGunMaxSpeed = 25.0f, kGunMaxMass = 400.0f;
constexpr float kGunFar = 12.0f, kGunFarTime = 0.5f, kGunMaxHold = 30.0f, kGunRange = 30.0f;
static inline float hold_clamp(float d) { return clampf(isfinite(d) ? d : kGunHoldMin, kGunHoldMin, kGunHoldMax); }
// the forward vector of a row-major view matrix in the row-vector convention: its third column (V[0][2], V[1][2], V[2][2])
static inline bool view_forward(const float V[16], float F[3])
{
	F[0] = V[2], F[1] = V[6], F[2] = V[10];
	const float l = sqrtf(F[0] * F[0] + F[1] * F[1] + F[2] * F[2]);
	if (!isfinite(l) || l < 0.5f || l > 2.0f)
		return false;
	F[0] /= l, F[1] /= l, F[2] /= l;
	return true;
}
// hold: velocity (T - p) * 12 towards T = C + F * hold, at most 25 m/s; returns |T - p|
static inline float gun_hold_vel(const float C[3], const float F[3], float hold, const float p[3], float out[3])
{
	const float T[3] = { C[0] + F[0] * hold, C[1] + F[1] * hold, C[2] + F[2] * hold };
	const float d[3] = { T[0] - p[0], T[1] - p[1], T[2] - p[2] };
	const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	float s = kGunGain;
	if (dist * kGunGain > kGunMaxSpeed)
		s = kGunMaxSpeed / dist;
	out[0] = d[0] * s, out[1] = d[1] * s, out[2] = d[2] * s;
	return dist;
}
// ------------------------------------------------------------------ physics gun: turning and distance (0.2.0-preview22)
// NxQuat is (x, y, z, w) and NxActor::getGlobalOrientation builds a row-major matrix with m00 = 1 - 2(y2 + z2) and
// m01 = 2(xy - zw) from it [code: PhysXCore 2.8.1.6 0x1012C460], the usual Hamilton convention, so the product below is the usual one
// and q' = r * q turns a body by r in world space.
constexpr float kGunTurnGain = 10.0f, kGunTurnMaxRate = 8.0f; // live hold: angular velocity = angle error * 10 /s, at most 8 rad/s
constexpr float kGunStepTurn = 0.2617994f, kGunStepDist = 0.5f; // hotkeys: 15 degrees, 0.5 m per press
static inline void cross3(const float a[3], const float b[3], float o[3])
{
	o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}
static inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline bool unit3(float v[3])
{
	const float l = sqrtf(dot3(v, v));
	if (!(l > 1e-6f) || !isfinite(l))
		return false;
	v[0] /= l, v[1] /= l, v[2] /= l;
	return true;
}
static inline void q_mul(const float a[4], const float b[4], float o[4])
{
	const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
	const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
	const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
	const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
	o[0] = x, o[1] = y, o[2] = z, o[3] = w;
}
static inline bool q_norm(float q[4])
{
	const float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	if (!(l > 0.5f && l < 2.0f))
		return false;
	for (int i = 0; i < 4; ++i)
		q[i] /= l;
	return true;
}
static inline void q_axis(const float axis[3], float ang, float o[4])
{
	const float s = sinf(0.5f * ang);
	o[0] = axis[0] * s, o[1] = axis[1] * s, o[2] = axis[2] * s, o[3] = cosf(0.5f * ang);
}
// v' = q v q* (q a unit quaternion)
static inline void q_rot(const float q[4], const float v[3], float o[3])
{
	const float u[3] = { q[0], q[1], q[2] };
	float t[3], t2[3];
	cross3(u, v, t);
	t[0] *= 2.0f, t[1] *= 2.0f, t[2] *= 2.0f;
	cross3(u, t, t2);
	for (int i = 0; i < 3; ++i)
		o[i] = v[i] + q[3] * t[i] + t2[i];
}
// the rotation vector (axis * angle, angle in [0, pi]) that turns 'from' into 'to': rv of to * from*
static inline void q_error(const float to[4], const float from[4], float rv[3])
{
	const float inv[4] = { -from[0], -from[1], -from[2], from[3] };
	float e[4];
	q_mul(to, inv, e);
	if (e[3] < 0.0f)
		for (int i = 0; i < 4; ++i)
			e[i] = -e[i];
	const float s = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
	if (!(s > 1e-7f))
	{
		rv[0] = rv[1] = rv[2] = 0.0f;
		return;
	}
	const float ang = 2.0f * atan2f(s, e[3]);
	rv[0] = e[0] / s * ang, rv[1] = e[1] / s * ang, rv[2] = e[2] / s * ang;
}
// the turn the user asked for, as one world rotation. yaw: about world up (+y), positive = the side facing the camera moves to the
// camera's right; pitch: about the camera's right axis, positive = that side moves up on screen; roll: about the view axis, positive
// = the top moves to the camera's right. F, Rt, Up: the camera's forward, right and up in world space. The signs are worked out
// from the camera vectors, so the world's handedness does not matter.
static inline bool gun_turn_quat(const float F[3], const float Rt[3], const float Up[3], float yaw, float pitch, float roll, float o[4])
{
	const float Y[3] = { 0.0f, 1.0f, 0.0f }, back[3] = { -F[0], -F[1], -F[2] };
	float t[3], a[4], b[4], c[4], ab[4];
	cross3(Y, back, t);
	const float sy = dot3(t, Rt) >= 0.0f ? 1.0f : -1.0f;
	cross3(Rt, back, t);
	const float sp = dot3(t, Up) >= 0.0f ? 1.0f : -1.0f;
	cross3(F, Up, t);
	const float sr = dot3(t, Rt) >= 0.0f ? 1.0f : -1.0f;
	q_axis(Y, sy * yaw, a);
	q_axis(Rt, sp * pitch, b);
	q_axis(F, sr * roll, c);
	q_mul(b, a, ab);
	q_mul(c, ab, o);
	return q_norm(o);
}
// live hold: the angular velocity that turns 'cur' towards 'target' (gain 10 /s, at most 8 rad/s)
static inline void gun_turn_rate(const float target[4], const float cur[4], float w[3])
{
	q_error(target, cur, w);
	float s = kGunTurnGain;
	const float m = sqrtf(dot3(w, w)) * kGunTurnGain;
	if (m > kGunTurnMaxRate)
		s = kGunTurnMaxRate / m * kGunTurnGain;
	w[0] *= s, w[1] *= s, w[2] *= s;
}

// 0.2.0-preview22: sort e[] by key d[] (insertion sort, stable; n is small), descending when 'desc'
static inline void sort_by_key(float *d, uintptr_t *e, int n, bool desc)
{
	for (int i = 1; i < n; ++i)
		for (int j = i; j > 0 && (desc ? d[j] > d[j - 1] : d[j] < d[j - 1]); --j)
		{
			const float t = d[j];
			d[j] = d[j - 1], d[j - 1] = t;
			const uintptr_t u = e[j];
			e[j] = e[j - 1], e[j - 1] = u;
		}
}

// auto-drop rule: nullptr = keep holding
static inline const char *gun_drop_why(float far_for, float held_for)
{
	if (far_for >= kGunFarTime)
		return "it stayed more than 12 m behind for 0.5 s";
	if (held_for >= kGunMaxHold)
		return "held for 30 s";
	return nullptr;
}

// ------------------------------------------------------------------ noclip / fly (research 8)
enum : unsigned { FK_W = 1, FK_S = 2, FK_A = 4, FK_D = 8, FK_UP = 16, FK_DOWN = 32, FK_FAST = 64 };
// unit direction: W / S along the camera's forward flattened to the ground, A / D along its right, up / down along world y
static inline void fly_dir(const float F[3], unsigned keys, float out[3])
{
	out[0] = out[1] = out[2] = 0.0f;
	float fx = F[0], fz = F[2];
	const float l = sqrtf(fx * fx + fz * fz);
	if (l > 1.0e-4f)
		fx /= l, fz /= l;
	else
		fx = 0.0f, fz = 1.0f;
	const float rx = fz, rz = -fx; // right = up x forward (left-handed, y up)
	float v[3] = { 0, 0, 0 };
	if (keys & FK_W) v[0] += fx, v[2] += fz;
	if (keys & FK_S) v[0] -= fx, v[2] -= fz;
	if (keys & FK_D) v[0] += rx, v[2] += rz;
	if (keys & FK_A) v[0] -= rx, v[2] -= rz;
	if (keys & FK_UP) v[1] += 1.0f;
	if (keys & FK_DOWN) v[1] -= 1.0f;
	const float m = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (m > 1.0e-4f)
		out[0] = v[0] / m, out[1] = v[1] / m, out[2] = v[2] / m;
}
static inline float fly_dt(float dt) { return isfinite(dt) && dt > 0.0f ? (dt > 0.1f ? 0.1f : dt) : 0.0f; }
// noclip: p += dir * speed * dt (dt at most 0.1 s), never below KillNode + 1.5 m when the KillNode is known
static inline void fly_step(float p[3], const float vel[3], float dt, bool kill_ok, float kill_y)
{
	const float t = fly_dt(dt);
	p[0] += vel[0] * t, p[1] += vel[1] * t, p[2] += vel[2] * t;
	if (kill_ok && p[1] < kill_y + 1.5f)
		p[1] = kill_y + 1.5f;
}
// NxBodyFlag / NxActorFlag bits (SDK 2.8.1; KINEMATIC 0x80 fixed by the game's own use at 0x4FE698) [code]
constexpr uint32_t kBF_DisableGravity = 0x1, kBF_Frozen = 0x7E, kAF_DisableCollision = 0x1;
struct FlySave
{
	bool grav;       // NX_BF_DISABLE_GRAVITY already set
	uint32_t frozen; // NX_BF_FROZEN_* bits already set
	bool coll;       // NX_AF_DISABLE_COLLISION already set
};
// body flag bits the add-on raises (only those not set already): noclip gravity + frozen, fly gravity only
static inline uint32_t fly_body_raise(int mode, const FlySave &s)
{
	uint32_t r = s.grav ? 0u : kBF_DisableGravity;
	if (mode == 0)
		r |= kBF_Frozen & ~s.frozen;
	return r;
}
static inline bool fly_actor_raise(int mode, const FlySave &s) { return mode == 0 && !s.coll; }

// ------------------------------------------------------------------ bring enemies: candidate rule (research 4.3)
struct Cand
{
	bool character, playable, placeholder, alive, boss, busy, fighting;
	float dist;
};
enum CandWhy { CW_OK = 0, CW_IGNORE, CW_BOSS, CW_BUSY, CW_NOT_FIGHTING, CW_NEAR };
static inline int cand_why(const Cand &c, bool fighting_only, float min_dist = 4.0f)
{
	if (!c.character || c.playable || c.placeholder || !c.alive)
		return CW_IGNORE;
	if (c.boss)
		return CW_BOSS;
	if (!(c.dist > min_dist))
		return CW_NEAR;
	if (fighting_only && !c.fighting)
		return CW_NOT_FIGHTING;
	if (c.busy)
		return CW_BUSY;
	return CW_OK;
}

} // namespace phys
