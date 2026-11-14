// cam_game.cpp - Watchmen Menu: camera group, game side. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split
// of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "cam_game.h"
#include "bordello.h"
#include "hooks_enemy.h"
#include "level.h"
#include "phys_game.h"
#include "settings.h"

// [until 0.2.0-preview7 the header src/cam_game.h, now part of cam_game.cpp; review finding MIN-7]
// cam_game.h - Watchmen Menu 0.2.0-preview6, camera group, game side (s20/research_camera.md). Was included once by
// watchmen_menu.cpp right after the hotkey section (it uses Status / Hero / derives_from / list helpers / SendByHash / the
// engine queue's hook / key_down / game_is_foreground, all defined above it). Nothing here has run in the game yet.
//
// How it works [code, research 1.4]: the renderer draws whatever is in the camera node held by SceneNode [0xE14324] +0x294
// after SceneNode::Update returns. The add-on's post-update hook (vtable slot 0x9FD310, already used by teleport) runs right
// there: cam_hook_post() calls the engine's own setters (SetWorldPos 0x47E785, SetWorldOrient 0x483468,
// Camera::SetFOVVertical 0x4A1EEB, Camera::SetNearClip 0x49E49C) on that camera, so the add-on is the last writer before the
// render. Before the next update cam_hook_pre() puts the game's own values back, so game logic always sees the game camera.
// No code byte is patched. Player lock / HUD / subtitles use the game's own key-based commands with the PlayerLib entity
// [0xE171CC] as the key (no game code uses that key); each has an exact undo.
//
// Present-time features (plain writes from 'present', after the update and before the next one, the same moment for the
// game's next update as the post-update hook): camera shake / recoil / low-health roll flags, finisher cuts flag, camera
// distance. They do not need the hook, so they work even when another mod holds slot 0x9FD310.
//
// Hook rules (as for every hook of the add-on): no log / ImGui / ReShade calls in the hook, counters and fixed rings only;
// 'present' logs. The shared state is under g_cam_lock.

// ---------------------------------------------------------------- engine setters (a table: the self-test host redirects it)
typedef void(__fastcall *CamSetV4_fn)(void *xform, void *edx, const float *v4);
typedef void(__fastcall *CamSetF_fn)(void *cam, void *edx, float v);
typedef void(__fastcall *CamSetB_fn)(void *node, void *edx, uint32_t b);
static uintptr_t g_camfn[5] = { game::kSetWorldPos, game::kSetWorldOrient, game::kSetFovV, game::kSetNearClip, game::kSetVisible };
#ifdef WM_SELFTEST
extern "C" __declspec(dllexport) void wm_test_cam_redirect(const uint32_t a[5])
{
	for (int i = 0; i < 5; ++i)
		g_camfn[i] = a[i] ? a[i] : g_camfn[i];
}
#endif
// build 14: the corpse mover (phys_game.cpp) moves a dead character's node with the same engine setter (redirected in tests)
void cam_set_world_pos(uintptr_t node, const float p[4]) { reinterpret_cast<CamSetV4_fn>(g_camfn[0])(reinterpret_cast<void *>(node + game::kNode_World), nullptr, p); }
static void cs_pos(uintptr_t cam, const float p[4]) { reinterpret_cast<CamSetV4_fn>(g_camfn[0])(reinterpret_cast<void *>(cam + game::kNode_World), nullptr, p); }
static void cs_ori(uintptr_t cam, const float q[4]) { reinterpret_cast<CamSetV4_fn>(g_camfn[1])(reinterpret_cast<void *>(cam + game::kNode_World), nullptr, q); }
static void cs_fov(uintptr_t cam, float v) { reinterpret_cast<CamSetF_fn>(g_camfn[2])(reinterpret_cast<void *>(cam), nullptr, v); }
static void cs_near(uintptr_t cam, float v) { reinterpret_cast<CamSetF_fn>(g_camfn[3])(reinterpret_cast<void *>(cam), nullptr, v); }
static void cs_vis(uintptr_t node, uint8_t v) { reinterpret_cast<CamSetB_fn>(g_camfn[4])(reinterpret_cast<void *>(node), nullptr, v); }

// ---------------------------------------------------------------- feature availability
// g_cam_feat_ok (the five setters match their signatures) and g_cam_live are defined in level.cpp before the hook (extern: wm_common.h)
char g_cam_feat_msg[240] = "not checked";
void cam_feature_check()
{
	char why[300];
	g_cam_feat_ok = true;
	for (const game::Signature &sg : game::kSigCam)
		if (g_cam_feat_ok && !sig_check(sg, why, sizeof(why)))
		{
			g_cam_feat_ok = false;
			snprintf(g_cam_feat_msg, sizeof(g_cam_feat_msg), "off (signature of %s at 0x%08X differs)", sg.what, (unsigned)sg.va);
			wlog(lvl::error, "Camera features: off (signature of %s at 0x%08X differs). Photo mode, first person and the field-of-view "
				"slider are disabled; camera shake, finisher shots and distance (plain writes) still work.", sg.what, (unsigned)sg.va);
		}
	if (g_cam_feat_ok)
		snprintf(g_cam_feat_msg, sizeof(g_cam_feat_msg), "ok");
}

// ---------------------------------------------------------------- small read helpers
int32_t rd32(uintptr_t a, int32_t dflt)
{
	int32_t v = dflt;
	return rd(a, v) ? v : dflt;
}
float rdf(uintptr_t a, float dflt)
{
	float v = dflt;
	return rd(a, v) ? v : dflt;
}
// element i of a list(entity), bounds-checked against the count cut to 1024 (list_get alone is not). 0.2.0-preview7 (MIN-8): a wrapper
// around script_list.h (nothing is read for a null list or a negative index, as before).
uintptr_t list_at(uintptr_t list, int i)
{
	GlobalMem g;
	return (list && i >= 0) ? slist::get(g, list, game::kEntityListTI, i, slist::Bound::cap1024()) : 0;
}
// camera held by a SceneNode handle slot (+0x294 view, +0x2A4 co-op viewport 1, ...)
static uintptr_t scene_cam(uint32_t off)
{
	const uintptr_t scene = rdp(game::kSceneNode);
	const uintptr_t h = scene ? rdp(scene + off) : 0;
	return h ? rdp(h) : 0;
}
static uintptr_t hero_pctrl(uintptr_t hero) { return rdp(members_of(hero) + game::kCR_PlayerCtrl); }
// the hero's CameraCtrl (CharacterRoot members +0x88 PlayerCtrl -> members +0x38), checked by class
static uintptr_t hero_cc(uintptr_t hero)
{
	const uintptr_t pcm = members_of(hero_pctrl(hero));
	const uintptr_t cc = pcm ? rdp(pcm + game::kPC_CameraCtrl) : 0;
	return cc && derives_from(cc, game::kClassCameraCtrl) ? cc : 0;
}
// mirror of CameraEvaluator 0x627A54: priority 5, 4, 1, 3, 6, then 0 if active; -1 none
static int active_cam_type(uintptr_t cc)
{
	const uintptr_t L = rdp(members_of(cc) + game::kCC_Cameras);
	static const int prio[5] = { 5, 4, 1, 3, 6 };
	for (int p : prio)
	{
		const uintptr_t e = list_at(L, p);
		if (e && rd32(members_of(e) + game::kCB_IsActive) == 1)
			return p;
	}
	const uintptr_t e0 = list_at(L, 0);
	return e0 && rd32(members_of(e0) + game::kCB_IsActive) == 1 ? 0 : -1;
}
// _scurrentcameradata of a CameraCtrl: the values CameraCtrl.StateActive passed to the setters this frame
static bool cur_cameradata(uintptr_t cc, float pos[3], float q[4], float &fov)
{
	const uintptr_t inst = rdp(members_of(cc) + game::kCC_CurData);
	const uintptr_t d = inst ? rdp(inst + 4) : 0;
	if (!d || !rd(d + game::kCD_Pos, *reinterpret_cast<float(*)[3]>(pos)) || !rd(d + game::kCD_Quat, *reinterpret_cast<float(*)[4]>(q)) ||
		!rd(d + game::kCD_Fov, fov))
		return false;
	return sane_float(pos[0], 1e5f) && sane_float(pos[1], 1e5f) && sane_float(pos[2], 1e5f) && cam::quat_sane(q) && fov >= 1.0f && fov <= 179.0f;
}
// a camera node's world matrix (16 floats at +0x58), checked
static bool cam_matrix(uintptr_t cam, float m[16])
{
	if (!cam || !rd(cam + game::kNode_World, *reinterpret_cast<float(*)[16]>(m)))
		return false;
	return cam::rows_ok(cam::from_world(m)) && sane_float(m[12], 1e5f) && sane_float(m[13], 1e5f) && sane_float(m[14], 1e5f);
}
// the PlayerLib entity: the add-on's key for the key-based commands
static uintptr_t cam_key() { return rdp(game::kPlayerLib); }
uintptr_t player_manager() { return rdp(members_of(cam_key()) + game::kPLib_PlayerManager); }
// SendByHash with a {Entity* key} argument block (padded: the engine reads 4 bytes)
static uint8_t send_key(uintptr_t target, uint32_t hash, uintptr_t key)
{
	uint32_t a[8] = { (uint32_t)key, 0, 0, 0, 0, 0, 0, 0 };
	return sbh()(reinterpret_cast<void *>(target), nullptr, hash, a);
}
static int other_lock_keys(uintptr_t hero)
{
	const uintptr_t pcm = members_of(hero_pctrl(hero));
	uintptr_t k[32];
	const int n = pcm ? list_read(rdp(pcm + game::kPC_LockRequesters), k, 32) : 0;
	const uintptr_t key = cam_key();
	int c = 0;
	for (int i = 0; i < n; ++i)
		c += k[i] != key;
	return c;
}

// ---------------------------------------------------------------- state shared by 'present' and the hook
CRITICAL_SECTION g_cam_lock;
bool g_cam_lock_ready = false;
enum : uint32_t { CAM_UNDO_SUBS = 1, CAM_UNDO_HUDS = 2, CAM_UNDO_UNLOCK = 4 };
struct CamShared
{
	// requests ('present' -> hook)
	int photo_req, fp_req;               // 0 none, 1 start, 2 stop
	uint32_t undo;                       // pending key-based undo (CAM_UNDO_*): sent with fresh pointers
	ULONGLONG undo_deadline;
	// options, copied every 'present'
	bool fov_on, fov_cuts;
	float fov_mul;
	bool hide_hud, hide_subs, hide_player, hide_partner;
	int fp_mode;
	bool fp_steer, fp_hide_head;
	float fp_fov, fp_up, fp_fwd, fp_near, fp_smooth;
	// photo mode: the pose ('present' integrates input; the hook sets the start pose)
	bool photo_on;
	float pos[3], yaw, pitch, roll, fov;
	float start_pos[3], start_yaw, start_pitch, start_fov;
	bool photo_hud, photo_subs;          // what this photo session disabled (for the undo)
	// first person
	bool fp_on;
	uintptr_t fp_hero;
	float look_yaw_off, look_yaw, look_pitch, view_yaw;
	bool fp_steered;                     // steering wrote nYaw this frame (P4)
	bool look_raw;                       // build 13: 'present' reads the mouse through DirectInput (mode 2 then steers the game camera)
	bool fp_sync_yaw;                    // build 13: mode 2 takes the game camera's heading once before it steers
	float fp_steer_ny;                   // 0.2.0-preview15: the nYaw the post hook wrote last (written again in the pre hook)
	// results (hook -> 'present'; 'present' clears them)
	int photo_result;                    // 1 started, -1 refused, 2 stopped
	char photo_why[160];
	uintptr_t photo_cam;
	int photo_hidden;
	int fp_result;                       // 1 started, -1 refused, 2 stopped
	char fp_why[160];
	bool fp_bone_ok, fp_bone_tried;
	const char *fp_handed;               // reason the game has the camera now (static text) or nullptr
	int undo_result;                     // bits sent by the last undo (for the log), -1 = dropped
	uint32_t undo_dropped;
	// probes in the hook
	int p1_left, p2_left;
};
static CamShared g_cs;
volatile LONG g_cam_writes = 0, g_cam_restores = 0, g_cam_foreign = 0, g_cam_fov_writes = 0, g_cam_insane = 0, g_cam_bone_fail = 0,
	g_cam_vis_calls = 0, g_cam_vis_stale = 0, g_cam_steer_writes = 0, g_cam_pre_calls = 0, g_cam_post_calls = 0,
	g_cam_steer_pre = 0; // 0.2.0-preview15: the steered heading written again before the update (review MINOR-8)
volatile DWORD g_cam_tid_pre = 0, g_cam_tid_post = 0, g_cam_tid_present = 0;

// what the add-on wrote last frame (cam_hook_pre puts the game's values back)
enum : uint32_t { CW_POS = 1, CW_ORI = 2, CW_FOV = 4, CW_NEAR = 8 };
struct CamOvr
{
	uintptr_t cam, type;
	uint32_t what;
	float g_pos[4], g_q[4], g_fov, g_near;   // the game's values (w = +0xB0)
	float a_pos[3], a_row2[3], a_fov, a_near; // read back right after the add-on's write (another writer = these changed)
};
static CamOvr g_ovr[4];
static volatile LONG g_ovr_n = 0;

static CamOvr *ovr_find(uintptr_t cam)
{
	for (LONG i = 0; i < g_ovr_n; ++i)
		if (g_ovr[i].cam == cam)
			return &g_ovr[i];
	return nullptr;
}

// write a camera (bits 'what'); the game's values are saved first (once per frame and camera). false: not written.
static bool cam_write(uintptr_t cam, uint32_t what, const float pos[3], const float q[4], float fov, float nearc)
{
	CamOvr *o = ovr_find(cam);
	if (!o)
	{
		if (g_ovr_n >= 4)
			return false;
		float m[16];
		CamOvr n = {};
		n.cam = cam;
		n.type = rdp(cam + 4);
		if (!n.type || !cam_matrix(cam, m) || !rd(cam + game::kNode_LocalPosW, n.g_pos[3]) || !rd(cam + game::kCam_Fov, n.g_fov) ||
			!rd(cam + game::kCam_Near, n.g_near) || !(n.g_fov >= 1.0f && n.g_fov <= 179.0f) || !sane_float(n.g_near))
		{
			InterlockedIncrement(&g_cam_insane);
			return false;
		}
		n.g_pos[0] = m[12], n.g_pos[1] = m[13], n.g_pos[2] = m[14];
		cam::mat_to_quat(cam::from_world(m), n.g_q);
		g_ovr[g_ovr_n] = n;
		o = &g_ovr[g_ovr_n];
		InterlockedIncrement(&g_ovr_n);
	}
	if (what & CW_POS)
	{
		const float p[4] = { pos[0], pos[1], pos[2], rdf(cam + game::kNode_LocalPosW, o->g_pos[3]) };
		cs_pos(cam, p);
	}
	if (what & CW_ORI)
		cs_ori(cam, q);
	if (what & CW_FOV)
		cs_fov(cam, cam::clampf(fov, 1.0f, 179.0f));
	if (what & CW_NEAR)
		cs_near(cam, nearc < 0.05f ? 0.05f : nearc);
	o->what |= what;
	rd(cam + game::kNode_WorldPos, o->a_pos);
	rd(cam + game::kNode_World + 0x20, o->a_row2);
	rd(cam + game::kCam_Fov, o->a_fov);
	rd(cam + game::kCam_Near, o->a_near);
	InterlockedIncrement(&g_cam_writes);
	return true;
}

static bool same3(const float a[3], const float b[3]) { return memcmp(a, b, 12) == 0; }

// before the update: the game's own values back on every camera the add-on wrote last frame
static void cam_restore_all()
{
	for (LONG i = 0; i < g_ovr_n; ++i)
	{
		const CamOvr &o = g_ovr[i];
		if (!o.cam || rdp(o.cam + 4) != o.type)
			continue; // not the same object any more: nothing to put back
		float p[3] = {}, r2[3] = {}, f = 0, nc = 0;
		rd(o.cam + game::kNode_WorldPos, p);
		rd(o.cam + game::kNode_World + 0x20, r2);
		rd(o.cam + game::kCam_Fov, f);
		rd(o.cam + game::kCam_Near, nc);
		const bool ours = (!(o.what & CW_POS) || same3(p, o.a_pos)) && (!(o.what & CW_ORI) || same3(r2, o.a_row2)) &&
			(!(o.what & CW_FOV) || cam::same_bits(f, o.a_fov)) && (!(o.what & CW_NEAR) || cam::same_bits(nc, o.a_near));
		if (!ours)
		{
			InterlockedIncrement(&g_cam_foreign); // another writer touched the camera between our write and now
			continue;
		}
		if (o.what & CW_POS)
			cs_pos(o.cam, o.g_pos);
		if (o.what & CW_ORI)
			cs_ori(o.cam, o.g_q);
		if (o.what & CW_FOV)
			cs_fov(o.cam, o.g_fov);
		if (o.what & CW_NEAR)
			cs_near(o.cam, o.g_near);
		InterlockedIncrement(&g_cam_restores);
	}
	InterlockedExchange(&g_ovr_n, 0);
}

// ---------------------------------------------------------------- hidden characters (photo mode) and the hidden head (first person)
struct VisSave { uintptr_t ent, node; uint8_t was; };
static VisSave g_vis[8];
static int g_vis_n = 0;
static VisSave g_head = {};
static bool g_head_hidden = false;

static uintptr_t visual_of(uintptr_t hero)
{
	const uintptr_t v = rdp(members_of(hero) + game::kCR_Visual);
	return v && derives_from(v, game::kClassCharacterVisual) ? v : 0;
}
static uintptr_t head_char_of(uintptr_t visual)
{
	const uintptr_t hc = rdp(members_of(visual) + game::kCV_HeadCtrl);
	return hc ? rdp(members_of(hc) + game::kHC_HeadCharacter) : 0;
}
static void vis_add(uintptr_t ent, uintptr_t node)
{
	uint8_t b = 1;
	if (!node || g_vis_n >= 8 || !rd(node + game::kNode_Visible, b))
		return;
	for (int i = 0; i < g_vis_n; ++i)
		if (g_vis[i].node == node)
			return;
	g_vis[g_vis_n++] = { ent, node, b };
}
// One snapshot of the characterlib's active list per hook frame (build 8, review B1): a node is only touched while its
// entity is still active. The per-frame hide path used to call Node::SetVisible (a virtual call) through the node pointers
// saved at photo-mode start without this check; a partner despawned by a script or a checkpoint restart in the same update
// would have been called through freed memory.
struct ActiveSnap { uintptr_t e[512]; int n; };
static void active_snapshot(ActiveSnap &a)
{
	const uintptr_t clm = members_of(rdp(game::kCharacterLib));
	a.n = clm ? list_read(rdp(clm + game::kCL_ActiveList), a.e, 512) : 0;
}
static bool snap_has(const ActiveSnap &a, uintptr_t e) { return e && in_array(a.e, a.n, e); }
static void vis_hide_all(const ActiveSnap &act)
{
	for (int i = 0; i < g_vis_n; ++i)
	{
		uint8_t b = 0;
		if (!snap_has(act, g_vis[i].ent))
		{
			InterlockedIncrement(&g_cam_vis_stale);
			continue;
		}
		if (rd(g_vis[i].node + game::kNode_Visible, b) && b != 0)
		{
			cs_vis(g_vis[i].node, 0);
			InterlockedIncrement(&g_cam_vis_calls);
		}
	}
}
static bool ent_active(uintptr_t e)
{
	static ActiveSnap act;
	active_snapshot(act);
	return snap_has(act, e);
}
static int vis_restore_all()
{
	int n = 0;
	for (int i = 0; i < g_vis_n; ++i)
	{
		uint8_t b = 0;
		if (ent_active(g_vis[i].ent) && rd(g_vis[i].node + game::kNode_Visible, b) && b != g_vis[i].was)
		{
			cs_vis(g_vis[i].node, g_vis[i].was);
			++n;
		}
	}
	g_vis_n = 0;
	return n;
}
static void head_restore()
{
	uint8_t b = 0;
	if (g_head_hidden && g_head.node && ent_active(g_head.ent) && rd(g_head.node + game::kNode_Visible, b) && b != g_head.was)
		cs_vis(g_head.node, g_head.was);
	g_head_hidden = false;
}

// ---------------------------------------------------------------- probes P1 / P2 (hook side: POD snapshots in fixed rings)
struct P1Hero
{
	uint32_t ent, cc, chcam, curdb, props_list[2], props_dw[8], props_x4[8];
	uint8_t is_view, mod_on[3];
	int8_t active, cam_on[7];
	uint32_t cams[7];
	int16_t shake_n, pc_locks;
	int32_t input_en, req_mode, run_mode, pc_input, phys;
	float cd_pos[3], cd_q[4], cd_fov, actual_dist, st[6], pc_dir[3], face, move;
};
struct P1Snap
{
	uint8_t phase, nh, vfly, mlocked, wrote;
	uint32_t tid;
	int32_t frame, ed2d4, mouse[5];
	float rdt, gdt, m2dc, m2e0;
	uint32_t cams[5], master58;
	char tname[5][24];
	float vpos[3], vrow0[3], vrow2[3], vfov, vnear, vfar, vw;
	LONG foreign;
	P1Hero h[2];
};
struct P2Bone { uint8_t ok; float v[3]; };
struct P2Hero { uint32_t ent, visual, headctrl, headchar; uint8_t human, vis[3]; P2Bone b[3]; float root[3], face; };
struct P2Snap { int32_t frame; uint32_t tid; uint8_t nh; P2Hero h[2]; };
static P1Snap g_p1_ring[32];
static P2Snap g_p2_ring[16];
static volatile LONG g_p1_w = 0, g_p2_w = 0;
static LONG g_p1_r = 0, g_p2_r = 0;

static void p1_capture(int phase)
{
	P1Snap s;
	memset(&s, 0, sizeof(s));
	s.phase = (uint8_t)phase;
	s.tid = GetCurrentThreadId();
	s.frame = rd32(game::kFrameCounter, -1);
	s.rdt = rdf(game::kRealDt), s.gdt = rdf(game::kGameDt);
	const uintptr_t scene = rdp(game::kSceneNode);
	s.m2dc = rdf(scene + game::kScene_GameTimeMul), s.m2e0 = rdf(scene + game::kScene_EditorTimeMul), s.ed2d4 = rd32(scene + game::kScene_EditorOn, -1);
	static const uint32_t offs[5] = { game::kScene_ViewCam, game::kScene_GameCam, game::kScene_AddCam1, game::kScene_AddCam2, game::kScene_AddCam3 };
	for (int i = 0; i < 5; ++i)
	{
		s.cams[i] = (uint32_t)scene_cam(offs[i]);
		const uintptr_t t = s.cams[i] ? rdp(s.cams[i] + 4) : 0;
		if (t)
			rd_cstr(rdp(t + 0x10), s.tname[i], sizeof(s.tname[i]));
	}
	s.master58 = (uint32_t)rdp(rdp(game::kRenderSingleton) + 0x58);
	const uintptr_t v = s.cams[0];
	if (v)
	{
		rd(v + game::kNode_WorldPos, s.vpos);
		rd(v + game::kNode_World, s.vrow0);
		rd(v + game::kNode_World + 0x20, s.vrow2);
		s.vfov = rdf(v + game::kCam_Fov), s.vnear = rdf(v + game::kCam_Near), s.vfar = rdf(v + game::kCam_Far), s.vw = rdf(v + game::kNode_LocalPosW);
		rd(v + game::kCam_DebugFly, s.vfly);
	}
	const uintptr_t m = rdp(game::kMouseDev);
	for (int i = 0; i < 5 && m; ++i)
		s.mouse[i] = rd32(m + game::kMouse_X + 4 * i);
	if (m)
		rd(m + game::kMouse_Locked, s.mlocked);
	s.foreign = g_cam_foreign;
	s.wrote = (uint8_t)g_ovr_n;
	const uintptr_t clm = members_of(rdp(game::kCharacterLib));
	const uintptr_t pl = clm ? rdp(clm + game::kCL_PlayableList) : 0;
	for (int i = 0, n = list_count(pl); i < 2 && i < n; ++i)
	{
		const uintptr_t e = list_get(pl, i);
		const uintptr_t cc = hero_cc(e);
		if (!e || !cc)
			continue;
		P1Hero &h = s.h[s.nh++];
		h.ent = (uint32_t)e, h.cc = (uint32_t)cc, h.is_view = cc == v;
		cur_cameradata(cc, h.cd_pos, h.cd_q, h.cd_fov);
		h.active = (int8_t)active_cam_type(cc);
		const uintptr_t L = rdp(members_of(cc) + game::kCC_Cameras);
		for (int k = 0; k < 7; ++k)
		{
			h.cams[k] = (uint32_t)list_at(L, k);
			h.cam_on[k] = h.cams[k] ? (int8_t)rd32(members_of(h.cams[k]) + game::kCB_IsActive, -1) : -1;
		}
		const uintptr_t M = rdp(members_of(cc) + game::kCC_Modifiers);
		for (int k = 0; k < 3; ++k)
		{
			const uintptr_t mo = list_at(M, k);
			h.mod_on[k] = mo ? (uint8_t)rd32(members_of(mo) + game::kCB_IsActive, 9) : 9;
			if (k == 0 && mo)
				h.shake_n = (int16_t)list_count(rdp(members_of(mo) + game::kShake_ListCount));
		}
		h.input_en = rd32(members_of(cc) + game::kCC_InputEnabled, -1);
		const uintptr_t ch = h.cams[0];
		if (ch && derives_from(ch, game::kClassCharacterCamera))
		{
			const uintptr_t chm = members_of(ch);
			h.chcam = (uint32_t)ch;
			h.actual_dist = rdf(chm + game::kChCam_ActualDist), h.req_mode = rd32(chm + game::kChCam_ReqMode, -1), h.run_mode = rd32(chm + game::kChCam_RunMode, -1);
			const uintptr_t smm = members_of(rdp(chm + game::kChCam_StateMgr));
			const uintptr_t st = smm ? rdp(rdp(smm + game::kSM_State) + 4) : 0;
			for (int k = 0; k < 6 && st; ++k)
				h.st[k] = rdf(st + 0x0C + 4 * k);
			h.curdb = smm ? (uint32_t)rdp(smm + game::kSM_CurItem) : 0;
			const uintptr_t pr = rdp(chm + game::kChCam_Props);
			if (pr)
			{
				rd(pr, h.props_list);
				const uintptr_t stg = rdp(pr);
				const uintptr_t arr = stg ? rdp(stg + 4) : 0;
				for (int k = 0; k < 8 && arr; ++k)
				{
					h.props_dw[k] = (uint32_t)rdp(arr + 4 * k);
					h.props_x4[k] = h.props_dw[k] ? (uint32_t)rdp(h.props_dw[k] + 4) : 0;
				}
			}
		}
		const uintptr_t pcm = members_of(hero_pctrl(e));
		h.pc_input = rd32(pcm + game::kPC_InputActive, -1);
		h.pc_locks = (int16_t)list_count(rdp(pcm + game::kPC_LockRequesters));
		rd(pcm + game::kPC_OldCamDir, h.pc_dir);
		h.phys = rd32(members_of(rdp(members_of(e) + game::kCR_Physics)) + game::kCP_State, -1);
		h.face = rdf(members_of(e) + game::kCR_FaceHeading), h.move = rdf(members_of(e) + game::kCR_MoveHeading);
	}
	const LONG w = g_p1_w;
	if (w - g_p1_r >= 32)
		return; // 'present' has not drained: drop (counted by the gap in the frame numbers)
	g_p1_ring[w % 32] = s;
	InterlockedIncrement(&g_p1_w);
}

static uint8_t bone_query(uintptr_t visual, int32_t bone, float out[3])
{
	struct { float ret[3]; int32_t bone; uint32_t pad[4]; } a = { { 0, 0, 0 }, bone, { 0, 0, 0, 0 } };
	const uint8_t ok = visual ? sbh()(reinterpret_cast<void *>(visual), nullptr, game::kHashBoneWorldPos, &a) : 0;
	memcpy(out, a.ret, 12);
	return ok;
}

static void p2_capture()
{
	P2Snap s;
	memset(&s, 0, sizeof(s));
	s.frame = rd32(game::kFrameCounter, -1);
	s.tid = GetCurrentThreadId();
	const uintptr_t clm = members_of(rdp(game::kCharacterLib));
	const uintptr_t pl = clm ? rdp(clm + game::kCL_PlayableList) : 0;
	for (int i = 0, n = list_count(pl); i < 2 && i < n; ++i)
	{
		const uintptr_t e = list_get(pl, i);
		if (!e || !derives_from(e, game::kClassCharacterRoot))
			continue;
		P2Hero &h = s.h[s.nh++];
		h.ent = (uint32_t)e;
		h.human = hero_pctrl(e) != 0;
		h.visual = (uint32_t)visual_of(e);
		h.headctrl = h.visual ? (uint32_t)rdp(members_of(h.visual) + game::kCV_HeadCtrl) : 0;
		h.headchar = h.visual ? (uint32_t)head_char_of(h.visual) : 0;
		const uintptr_t nodes[3] = { e, h.visual, h.headchar };
		for (int k = 0; k < 3; ++k)
		{
			h.vis[k] = 9;
			if (nodes[k])
				rd(nodes[k] + game::kNode_Visible, h.vis[k]);
		}
		static const int32_t bones[3] = { game::kBoneHead, game::kBoneNeck, game::kBoneGamePivot };
		for (int k = 0; k < 3 && h.visual; ++k)
			h.b[k].ok = bone_query(h.visual, bones[k], h.b[k].v);
		rd(e + game::kNode_WorldPos, h.root);
		h.face = rdf(members_of(e) + game::kCR_FaceHeading);
	}
	const LONG w = g_p2_w;
	if (w - g_p2_r >= 16)
		return;
	g_p2_ring[w % 16] = s;
	InterlockedIncrement(&g_p2_w);
}

// ---------------------------------------------------------------- the hook's view of the heroes (fresh pointers every call)
HookHeroes hook_heroes()
{
	HookHeroes h = {};
	h.active = -1;
	const uintptr_t clm = members_of(rdp(game::kCharacterLib));
	const uintptr_t pl = clm ? rdp(clm + game::kCL_PlayableList) : 0;
	int first = -1;
	for (int i = 0, n = list_count(pl); i < 2 && i < n; ++i)
	{
		const uintptr_t e = list_get(pl, i);
		if (!e || !derives_from(e, game::kClassCharacterRoot))
			continue;
		const int k = h.n++;
		h.e[k] = e;
		h.human[k] = hero_pctrl(e) != 0;
		if (!h.human[k])
			continue;
		if (first < 0)
			first = k;
		int32_t id = -1;
		if (h.active < 0 && rd(members_of(hero_pctrl(e)) + game::kPC_InputId, id) && id == 0)
			h.active = k;
	}
	if (h.active < 0)
		h.active = first;
	return h;
}

// ---------------------------------------------------------------- photo mode, first person (hook side)
static float g_fp_eye_s[3];
static bool g_fp_eye_init = false;
static cam::Hysteresis g_fp_hyst = {};
static const char *g_fp_reason_now = nullptr;

static void photo_start_hook(const HookHeroes &hh)
{
	CamShared &c = g_cs;
	const uintptr_t cam = scene_cam(game::kScene_ViewCam);
	float m[16], fov = 0;
	const uintptr_t key = cam_key(), pm = player_manager();
	if (!cam || !cam_matrix(cam, m) || !rd(cam + game::kCam_Fov, fov) || !(fov >= 1.0f && fov <= 179.0f))
	{
		c.photo_result = -1;
		snprintf(c.photo_why, sizeof(c.photo_why), "no sane view camera (SceneNode +0x294)");
		return;
	}
	if (!key || !pm)
	{
		c.photo_result = -1;
		snprintf(c.photo_why, sizeof(c.photo_why), "PlayerLib / PlayerManager not found");
		return;
	}
	send_key(pm, game::kHashLockAll, key);
	c.photo_hud = c.hide_hud && send_key(pm, game::kHashDisableHUDs, key);
	c.photo_subs = c.hide_subs && send_key(pm, game::kHashDisableSubs, key);
	if (c.hide_hud && !c.photo_hud)
		c.photo_hud = true; // not handled: still undo it (removing a missing key is a no-op [code])
	if (c.hide_subs && !c.photo_subs)
		c.photo_subs = true;
	const cam::M3 r = cam::from_world(m);
	c.pos[0] = c.start_pos[0] = m[12], c.pos[1] = c.start_pos[1] = m[13], c.pos[2] = c.start_pos[2] = m[14];
	cam::yaw_pitch_of(r, c.yaw, c.pitch);
	c.start_yaw = c.yaw, c.start_pitch = c.pitch;
	c.roll = 0.0f;
	c.fov = c.start_fov = fov;
	g_vis_n = 0;
	c.photo_hidden = 0;
	for (int i = 0; i < hh.n; ++i)
	{
		const bool want = hh.human[i] ? c.hide_player : c.hide_partner;
		if (!want)
			continue;
		const uintptr_t vis = visual_of(hh.e[i]);
		vis_add(hh.e[i], hh.e[i]);
		vis_add(hh.e[i], vis);
		vis_add(hh.e[i], vis ? head_char_of(vis) : 0);
		++c.photo_hidden;
	}
	c.photo_on = true;
	c.photo_cam = cam;
	c.photo_result = 1;
}

static void photo_stop_hook()
{
	CamShared &c = g_cs;
	c.undo |= CAM_UNDO_UNLOCK | (c.photo_hud ? CAM_UNDO_HUDS : 0) | (c.photo_subs ? CAM_UNDO_SUBS : 0);
	c.undo_deadline = GetTickCount64() + 3000;
	c.photo_hud = c.photo_subs = false;
	vis_restore_all();
	c.photo_on = false;
	c.photo_cam = 0;
	c.photo_result = 2;
}

// key-based undo, in reverse order of enter (subtitles, HUDs, player), with fresh pointers; kept until the PlayerManager exists
static void undo_step()
{
	CamShared &c = g_cs;
	if (!c.undo)
		return;
	const uintptr_t key = cam_key(), pm = player_manager();
	if (!key || !pm)
	{
		if (GetTickCount64() > c.undo_deadline)
		{
			c.undo_dropped = c.undo;
			c.undo = 0;
			c.undo_result = -1;
		}
		return;
	}
	int sent = 0;
	if (c.undo & CAM_UNDO_SUBS)
		send_key(pm, game::kHashEnableSubs, key), sent |= CAM_UNDO_SUBS;
	if (c.undo & CAM_UNDO_HUDS)
		send_key(pm, game::kHashEnableHUDs, key), sent |= CAM_UNDO_HUDS;
	if (c.undo & CAM_UNDO_UNLOCK)
		send_key(pm, game::kHashUnlockAll, key), sent |= CAM_UNDO_UNLOCK;
	c.undo = 0;
	c.undo_result = sent;
}

static void photo_frame_hook(const ActiveSnap &act)
{
	CamShared &c = g_cs;
	const uintptr_t cam = scene_cam(game::kScene_ViewCam);
	if (!cam)
		return;
	c.photo_cam = cam; // a cutscene cut / the end of a tour: the free pose stays, the new camera gets it
	const cam::M3 b = cam::basis(c.yaw, c.pitch, c.roll);
	float q[4];
	cam::mat_to_quat(b, q);
	cam_write(cam, CW_POS | CW_ORI | CW_FOV, c.pos, q, c.fov, 0.0f);
	vis_hide_all(act);
}

static bool fp_hero_state(uintptr_t hero, uintptr_t cc, cam::GameState &g)
{
	const Hero h = read_hero(hero);
	g.view_is_cc = scene_cam(game::kScene_ViewCam) == cc;
	g.active_type = active_cam_type(cc);
	g.phys_state = h.phys_state;
	uint32_t ret = 0;
	const uintptr_t phys = rdp(members_of(hero) + game::kCR_Physics);
	g.grappling = phys && sbh()(reinterpret_cast<void *>(phys), nullptr, game::kHashIsGrappling, &ret) && ret;
	g.other_lock_keys = other_lock_keys(hero);
	g.health = h.found ? h.health : 0.0f;
	return h.found;
}

// the hero camera's exploration state (cameracharacterstate data: +0x14 nPitch, +0x18 nYaw) while the exploration camera runs
// (CharacterCamera run mode 0); 0 in fights and other cameras
LONG g_cam_fp_game_miss = 0; // build 11: frames in "follow the game camera" without an exploration camera (the facing was used)
static uintptr_t explore_state(uintptr_t cc)
{
	const uintptr_t ch = list_at(rdp(members_of(cc) + game::kCC_Cameras), 0);
	if (!ch || !derives_from(ch, game::kClassCharacterCamera) || rd32(members_of(ch) + game::kChCam_RunMode, -1) != 0)
		return 0;
	const uintptr_t smm = members_of(rdp(members_of(ch) + game::kChCam_StateMgr));
	return smm ? rdp(rdp(smm + game::kSM_State) + 4) : 0;
}

static void fp_frame_hook(const ActiveSnap &act)
{
	CamShared &c = g_cs;
	const uintptr_t hero = c.fp_hero;
	const uintptr_t cc = snap_has(act, hero) ? hero_cc(hero) : 0; // build 8 (B1): the saved hero must still be active
	if (!hero || !cc)
	{
		c.fp_handed = "the hero or its camera is gone";
		head_restore();
		return;
	}
	cam::GameState g = {};
	fp_hero_state(hero, cc, g);
	const char *why = cam::handback_reason(g);
	const bool handed = cam::hyst_step(g_fp_hyst, why != nullptr, GetTickCount64());
	if (why)
		g_fp_reason_now = why;
	if (handed)
	{
		c.fp_handed = g_fp_reason_now ? g_fp_reason_now : "settling";
		head_restore();
		g_fp_eye_init = false;
		return;
	}
	c.fp_handed = nullptr;
	g_fp_reason_now = nullptr;
	// head point: the game's own bone query (HEAD = 0); fallback root + 1.60 m
	const uintptr_t vis = visual_of(hero);
	float root[3] = { 0, 0, 0 }, head[3];
	rd(hero + game::kNode_WorldPos, root);
	const uint8_t ok = bone_query(vis, game::kBoneHead, head);
	const float dx = head[0] - root[0], dy = head[1] - root[1], dz = head[2] - root[2];
	const bool good = ok && sane_float(head[0], 1e5f) && sane_float(head[1], 1e5f) && sane_float(head[2], 1e5f) && dx * dx + dy * dy + dz * dz <= 9.0f &&
		(head[0] != 0.0f || head[1] != 0.0f || head[2] != 0.0f);
	if (!c.fp_bone_tried)
	{
		c.fp_bone_tried = true;
		c.fp_bone_ok = good;
	}
	if (!good)
	{
		InterlockedIncrement(&g_cam_bone_fail);
		head[0] = root[0], head[1] = root[1] + game::kAiEyeHeight, head[2] = root[2];
	}
	float fh = rdf(members_of(hero) + game::kCR_FaceHeading, 0.0f);
	if (!sane_float(fh, 100.0f))
		fh = 0.0f;
	const cam::V3 bf = cam::heading_dir(fh);
	float eye[3] = { head[0] + bf.x * c.fp_fwd, head[1] + c.fp_up, head[2] + bf.z * c.fp_fwd };
	if (!g_fp_eye_init)
	{
		memcpy(g_fp_eye_s, eye, sizeof(eye));
		g_fp_eye_init = true;
	}
	const float k = 1.0f - cam::clampf(c.fp_smooth, 0.0f, 0.9f);
	for (int i = 0; i < 3; ++i)
		g_fp_eye_s[i] += (eye[i] - g_fp_eye_s[i]) * k;
	// 0.2.0-preview16: the add-on's view yaw equals nYaw itself [measured in the game, build 15: with view = nYaw - pi the hero walked
	// toward the viewer from the first frame, before any mouse input]. GetLookDir 0x645C80 adds pi, but the add-on's yaw (cam::basis,
	// the hero's facing convention) is half a turn from the angle GetLookDir turns into a direction, so the two cancel.
	// build 11 mode 2: the view heading is the game's own exploration camera heading (nYaw, GetLookDir 0x645C80), which the
	// game turns from the mouse / stick with its own sensitivity; so the hero walks where you look. Fight and other cameras: the
	// hero's facing (no add-on yaw), counted in g_cam_fp_game_miss.
	// build 13: with the raw mouse, mode 2 is the add-on's own heading (smooth) and the game camera is steered to it below, so the
	// hero still walks where you look; the first frame takes the game camera's heading, so switching modes does not jump.
	float game_yaw = 0.0f;
	bool have_game_yaw = false;
	if (c.fp_mode == 2)
	{
		const uintptr_t st = explore_state(cc);
		float ny = 0.0f;
		if (st && rd(st + game::kCS_Yaw, ny) && sane_float(ny, 100.0f))
			game_yaw = cam::wrap_pi(ny), have_game_yaw = true;
		else
			InterlockedIncrement(&g_cam_fp_game_miss);
		if (c.look_raw && c.fp_sync_yaw)
		{
			c.look_yaw = have_game_yaw ? game_yaw : cam::wrap_pi(fh);
			c.fp_sync_yaw = false;
		}
	}
	else
		c.fp_sync_yaw = true;
	const float yaw = c.fp_mode == 1 ? cam::wrap_pi(c.look_yaw)
		: c.fp_mode == 2 ? (c.look_raw ? cam::wrap_pi(c.look_yaw) : have_game_yaw ? game_yaw : cam::wrap_pi(fh))
		: cam::wrap_pi(fh + c.look_yaw_off);
	const float pitch = cam::clampf(c.look_pitch, -1.4f, 1.4f);
	c.view_yaw = yaw;
	float q[4];
	cam::mat_to_quat(cam::basis(yaw, pitch, 0.0f), q);
	cam_write(cc, CW_POS | CW_ORI | CW_FOV | CW_NEAR, g_fp_eye_s, q, c.fp_fov, c.fp_near);
	// own head hidden (render-only flag), saved once, restored on hand-back / off
	if (c.fp_hide_head)
	{
		const uintptr_t hc = head_char_of(vis);
		if (hc && (!g_head_hidden || g_head.node != hc))
		{
			head_restore();
			uint8_t b = 1;
			if (rd(hc + game::kNode_Visible, b))
				g_head = { hero, hc, b }, g_head_hidden = true;
		}
		uint8_t b = 0;
		if (g_head_hidden && rd(g_head.node + game::kNode_Visible, b) && b != 0)
			cs_vis(g_head.node, 0), InterlockedIncrement(&g_cam_vis_calls);
	}
	else
		head_restore();
	// mode 1 steering (experimental, probe P4 decides): the exploration camera's nYaw = view yaw (0.2.0-preview16; see mode 2 above)
	c.fp_steered = false;
	if ((c.fp_mode == 1 && c.fp_steer) || (c.fp_mode == 2 && c.look_raw))
	{
		const uintptr_t st = explore_state(cc);
		c.fp_steer_ny = cam::wrap_pi(yaw);
		if (st && wr<float>(st + game::kCS_Yaw, c.fp_steer_ny))
			c.fp_steered = true, InterlockedIncrement(&g_cam_steer_writes);
	}
}

static void fp_start_hook(const HookHeroes &hh)
{
	CamShared &c = g_cs;
	const uintptr_t hero = hh.active >= 0 ? hh.e[hh.active] : 0;
	const uintptr_t cc = hero_cc(hero);
	if (!hero || !cc)
	{
		c.fp_result = -1;
		snprintf(c.fp_why, sizeof(c.fp_why), "no human-controlled hero with a CameraCtrl");
		return;
	}
	float fh = rdf(members_of(hero) + game::kCR_FaceHeading, 0.0f);
	if (!sane_float(fh, 100.0f))
		fh = 0.0f;
	c.fp_hero = hero;
	c.look_yaw_off = 0.0f, c.look_yaw = fh, c.look_pitch = 0.0f;
	c.fp_sync_yaw = true;
	c.fp_bone_tried = c.fp_bone_ok = false;
	c.fp_handed = nullptr;
	g_fp_eye_init = false;
	g_fp_hyst = cam::Hysteresis();
	g_fp_reason_now = nullptr;
	c.fp_on = true;
	c.fp_result = 1;
	int32_t type = -1;
	rd(members_of(hero) + game::kCR_CharacterType, type);
	snprintf(c.fp_why, sizeof(c.fp_why), "%s", type == game::kCharType_NiteOwl ? "Nite Owl" : type == game::kCharType_Rorschach ? "Rorschach" : "hero");
}

static void fp_stop_hook()
{
	CamShared &c = g_cs;
	head_restore();
	c.fp_on = false;
	c.fp_hero = 0;
	c.fp_handed = nullptr;
	c.fp_result = 2;
}

// FOV slider: the FOV CameraCtrl.StateActive just set, times the multiplier, on cameras the add-on does not own this frame
static void fov_frame_hook(const HookHeroes &hh)
{
	CamShared &c = g_cs;
	const uintptr_t v0 = scene_cam(game::kScene_ViewCam), v1 = scene_cam(game::kScene_AddCam1);
	for (int i = 0; i < hh.n; ++i)
	{
		if (!hh.human[i])
			continue;
		const uintptr_t cc = hero_cc(hh.e[i]);
		if (!cc || (cc != v0 && cc != v1))
			continue;
		const CamOvr *o = ovr_find(cc);
		if (o && (o->what & (CW_POS | CW_ORI | CW_FOV)))
			continue; // photo mode / first person own it this frame
		const int t = active_cam_type(cc);
		if (!(t == 0 || (c.fov_cuts && t == game::kCamTypeCuts)))
			continue;
		float p[3], q[4], base = 0;
		if (!cur_cameradata(cc, p, q, base))
			continue;
		if (cam_write(cc, CW_FOV, p, q, cam::clampf(base * c.fov_mul, 5.0f, 150.0f), 0.0f))
			InterlockedIncrement(&g_cam_fov_writes);
	}
}

// ---------------------------------------------------------------- the two hook phases
static bool g_cam_rc_own = false;
static void cam_rc_begin()
{
	g_cam_rc_own = g_rcache_thread == 0;
	if (g_cam_rc_own)
		rcache_begin_frame();
}
static void cam_rc_end()
{
	if (g_cam_rc_own)
		rcache_end_frame();
	g_cam_rc_own = false;
}

void cam_hook_pre()
{
	if (!g_cam_lock_ready)
		return;
	EnterCriticalSection(&g_cam_lock);
	cam_rc_begin();
	g_cam_tid_pre = GetCurrentThreadId();
	InterlockedIncrement(&g_cam_pre_calls);
	if (g_cs.p1_left > 0)
		p1_capture(0);
	cam_restore_all();
	// 0.2.0-preview15 (review MINOR-8): the steered heading again before the update, so the game adds its own mouse delta to the
	// add-on's heading (not to last frame's) when it builds the movement basis; the post hook writes the new heading afterwards
	// (only while the settings still ask for steering: a mode change between two frames must not write last frame's heading)
	if (g_cs.fp_on && g_cs.fp_steered && ((g_cs.fp_mode == 1 && g_cs.fp_steer) || (g_cs.fp_mode == 2 && g_cs.look_raw)))
	{
		const uintptr_t st = explore_state(hero_cc(g_cs.fp_hero));
		if (st && wr<float>(st + game::kCS_Yaw, g_cs.fp_steer_ny))
			InterlockedIncrement(&g_cam_steer_pre);
	}
	cam_rc_end();
	LeaveCriticalSection(&g_cam_lock);
}

void cam_hook_post()
{
	if (!g_cam_lock_ready)
		return;
	EnterCriticalSection(&g_cam_lock);
	cam_rc_begin();
	g_cam_tid_post = GetCurrentThreadId();
	InterlockedIncrement(&g_cam_post_calls);
	CamShared &c = g_cs;
	if (c.p1_left > 0)
	{
		p1_capture(1);
		--c.p1_left;
	}
	const HookHeroes hh = hook_heroes();
	if (c.photo_req == 2)
	{
		if (c.photo_on)
			photo_stop_hook();
		c.photo_req = 0;
	}
	if (c.fp_req == 2)
	{
		if (c.fp_on)
			fp_stop_hook();
		c.fp_req = 0;
	}
	undo_step();
	if (c.photo_req == 1)
	{
		if (!c.photo_on)
			photo_start_hook(hh);
		c.photo_req = 0;
		undo_step(); // nothing pending normally; a stop + start in one frame keeps the order unlock -> lock
	}
	if (c.fp_req == 1)
	{
		if (!c.fp_on)
			fp_start_hook(hh);
		c.fp_req = 0;
	}
	if (c.photo_on || c.fp_on)
	{
		static ActiveSnap act; // hook thread only (under g_cam_lock)
		active_snapshot(act);
		if (c.photo_on)
			photo_frame_hook(act);
		else
			fp_frame_hook(act);
	}
	if (c.fov_on && c.fov_mul != 1.0f)
		fov_frame_hook(hh);
	if (c.p2_left > 0)
	{
		p2_capture();
		--c.p2_left;
	}
	cam_rc_end();
	LeaveCriticalSection(&g_cam_lock);
}

// =====================================================================================================================
// 'present' side
// =====================================================================================================================
CamSt g_photo_st = CamSt::off, g_fp_st = CamSt::off;
volatile LONG g_cam_btn_photo = 0, g_cam_btn_fp = 0; // overlay buttons / hotkeys: toggle requests
static bool g_photo_set_freeze = false;
char g_photo_msg[300] = "", g_fp_msg[300] = "";
static char g_cam_msg[300] = "";
int g_photo_msg_level = 0, g_fp_msg_level = 0;
static uintptr_t g_cam_lsc = 0, g_cam_clm = 0;
static bool g_cam_hook_warned = false;
static bool g_cam_fov_dirty = false;
const char *g_fp_handed_logged = nullptr;
static bool g_fp_handed_was = false;
// input integration state
struct PadState { bool ok; uint16_t buttons; float lx, ly, rx, ry, lt, rt; };
static uint16_t g_pad_prev = 0;
static bool g_key_prev[256];
static ULONGLONG g_fov_hold_at = 0;

#ifdef WM_SELFTEST
static volatile LONG g_test_pad_on = 0;
static PadState g_test_pad = {};
extern "C" __declspec(dllexport) void wm_test_set_pad(int connected, int buttons, float lx, float ly, float rx, float ry, float lt, float rt)
{
	g_test_pad = { connected != 0, (uint16_t)buttons, lx, ly, rx, ry, lt, rt };
	InterlockedExchange(&g_test_pad_on, 1);
}
static PadState pad_read()
{
	PadState p = g_test_pad;
	if (!InterlockedCompareExchange(&g_test_pad_on, 0, 0))
		p.ok = false;
	return p;
}
#else
// XInput: the game's own module (xinput1_3.dll, imported by the exe [measured: IAT 0x9E5350]), ordinal 2 = XInputGetState
struct XGamepad { uint16_t buttons; uint8_t lt, rt; int16_t lx, ly, rx, ry; };
struct XState { uint32_t packet; XGamepad pad; };
typedef DWORD(WINAPI *XInputGetState_fn)(DWORD, XState *);
static PadState pad_read()
{
	static XInputGetState_fn fn = nullptr;
	static bool tried = false;
	PadState p = {};
	if (!tried)
	{
		tried = true;
		HMODULE h = GetModuleHandleW(L"xinput1_3.dll");
		if (h)
			fn = reinterpret_cast<XInputGetState_fn>(reinterpret_cast<void *>(GetProcAddress(h, reinterpret_cast<LPCSTR>(2))));
	}
	XState s = {};
	if (!fn || fn(0, &s) != 0)
		return p;
	auto axis = [](int16_t v) {
		float f = v / 32767.0f;
		if (f < -1.0f)
			f = -1.0f;
		const float dz = 0.15f;
		return fabsf(f) < dz ? 0.0f : (f > 0 ? (f - dz) : (f + dz)) / (1.0f - dz);
	};
	p.ok = true;
	p.buttons = s.pad.buttons;
	p.lx = axis(s.pad.lx), p.ly = axis(s.pad.ly), p.rx = axis(s.pad.rx), p.ry = axis(s.pad.ry);
	p.lt = s.pad.lt / 255.0f, p.rt = s.pad.rt / 255.0f;
	return p;
}
#endif
enum : uint16_t { XB_UP = 0x0001, XB_DOWN = 0x0002, XB_BACK = 0x0020, XB_LB = 0x0100, XB_RB = 0x0200, XB_A = 0x1000, XB_X = 0x4000, XB_Y = 0x8000 };

static bool key_edge(int vk)
{
	const bool d = key_down(vk);
	const bool e = d && !g_key_prev[vk & 0xFF];
	g_key_prev[vk & 0xFF] = d;
	return e;
}

// ---------------------------------------------------------------- build 13: the mouse read directly (DirectInput, relative axes)
// Why [read from code]: MouseWin32::Update 0x45C504 (prev = cur; GetCursorPos; ScreenToClient) and, while the mouse is locked
// (+0x28), cur -= the client centre, SetCursorPos(centre), prev = 0. So the game's delta is the Windows cursor's (pointer speed
// and "enhance pointer precision" applied), in whole pixels, and motion that arrives between GetCursorPos and SetCursorPos is lost
// at every recentring. Paused, the game unlocks the cursor (no recentring), which is why mouse look felt smooth only then (user
// report). A DirectInput mouse in background / non-exclusive mode gets the device's own counts since the last read, untouched by
// the cursor; the game's cursor handling is not changed. Loaded from System32 on first use; without the game window (or if
// anything fails) the game's delta is used as before.
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
namespace rawm {
static const GUID kSysMouse = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static const GUID kIID_DI8A = { 0xBF798030, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
static GUID kAxisX = { 0xA36D02E0, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static GUID kAxisY = { 0xA36D02E1, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static GUID kAxisZ = { 0xA36D02E2, 0xC9F3, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };
static DIOBJECTDATAFORMAT kObj[3] = {
	{ &kAxisX, 0, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0 },
	{ &kAxisY, 4, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0 },
	{ &kAxisZ, 8, DIDFT_AXIS | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0 },
};
static DIDATAFORMAT kFmt = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, sizeof(DIMOUSESTATE), 3, kObj };
typedef HRESULT(WINAPI *Create_t)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
static IDirectInput8A *g_di = nullptr;
static IDirectInputDevice8A *g_dev = nullptr;
static bool g_fresh = false;
static char g_why[200] = "not started (photo mode or first person starts it)";
static long g_reads = 0, g_lost = 0;
// 0.2.0-preview15 (review MINOR-6): a failed start is tried again every 5 s, six times in all (the window can be missing during a
// device reset; DirectInput can fail once)
static int g_tries = 0;
static ULONGLONG g_next_try = 0;
static const int kMaxTries = 6;
// 0.2.0-preview15 (review MINOR-7): after 30 failed reads in a row (another program holds the mouse exclusively) the game's delta
// is used until a read works again
static int g_fail_run = 0;
static bool g_fallback = false;
static const int kFailRun = 30;

static HWND game_window()
{
	HWND h = FindWindowW(L"Watchmen 2", nullptr); // the game's window class (RegisterClassA "Watchmen 2", measured: ReShade.log)
	DWORD pid = 0;
	if (h)
		GetWindowThreadProcessId(h, &pid);
	return (h && pid == GetCurrentProcessId()) ? h : nullptr;
}
static void start_failed(const char *what)
{
	++g_tries;
	g_next_try = GetTickCount64() + 5000;
	if (g_tries < kMaxTries)
		snprintf(g_why, sizeof(g_why), "%s; the game's cursor delta is used (try %d of %d, again in 5 s)", what, g_tries, kMaxTries);
	else
		snprintf(g_why, sizeof(g_why), "%s; the game's cursor delta is used (gave up after %d tries)", what, kMaxTries);
	if (g_tries == 1 || g_tries == kMaxTries)
		wlog(lvl::warn, "Camera: %s.", g_why);
}
// called outside g_cam_lock (review NIT-5: LoadLibrary and COM creation never run under the camera lock)
static void start()
{
	if (g_dev || g_tries >= kMaxTries || GetTickCount64() < g_next_try)
		return;
	const HWND w = game_window();
	if (!w)
	{
		start_failed("the game window was not found");
		return;
	}
	HMODULE m = LoadLibraryExW(L"dinput8.dll", nullptr, 0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
	const Create_t create = m ? reinterpret_cast<Create_t>(reinterpret_cast<void *>(GetProcAddress(m, "DirectInput8Create"))) : nullptr;
	HRESULT hr = create ? create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, kIID_DI8A, reinterpret_cast<void **>(&g_di), nullptr) : E_FAIL;
	if (SUCCEEDED(hr))
		hr = g_di->CreateDevice(kSysMouse, &g_dev, nullptr);
	if (SUCCEEDED(hr))
		hr = g_dev->SetDataFormat(&kFmt);
	if (SUCCEEDED(hr))
		hr = g_dev->SetCooperativeLevel(w, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND);
	if (FAILED(hr))
	{
		if (g_dev)
			g_dev->Release(), g_dev = nullptr;
		if (g_di)
			g_di->Release(), g_di = nullptr;
		char what[80];
		snprintf(what, sizeof(what), "DirectInput mouse not available (0x%08lX)", (unsigned long)hr);
		start_failed(what);
		return;
	}
	g_dev->Acquire();
	g_fresh = true;
	g_fail_run = 0, g_fallback = false;
	snprintf(g_why, sizeof(g_why), "%s", "raw (DirectInput): the mouse's own counts, no pointer acceleration, nothing lost to the game's re-centring");
	wlog(lvl::info, "Camera: mouse look reads the mouse directly (DirectInput, non-exclusive, background); the game's own mouse handling is unchanged.");
}
// counts since the last call; false when the raw mouse is not in use (then the caller uses the game's delta)
static bool read(float &dx, float &dy)
{
	dx = dy = 0.0f;
	if (!g_dev)
		return false;
	DIMOUSESTATE st = {};
	HRESULT hr = g_dev->GetDeviceState(sizeof(st), &st);
	if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED)
	{
		++g_lost;
		g_dev->Acquire();
		hr = g_dev->GetDeviceState(sizeof(st), &st);
		g_fresh = true;
	}
	if (FAILED(hr))
	{
		if (++g_fail_run < kFailRun)
			return true; // still the raw source: no motion this frame (the game's delta would be in other units)
		if (!g_fallback)
		{
			g_fallback = true;
			snprintf(g_why, sizeof(g_why), "raw (DirectInput) is failing (0x%08lX, %d reads in a row); the game's cursor delta is used until it reads "
				"again", (unsigned long)hr, g_fail_run);
			wlog(lvl::warn, "Camera: the raw mouse failed %d reads in a row (0x%08lX, another program may hold the mouse); mouse look uses the "
				"game's cursor delta until it reads again.", g_fail_run, (unsigned long)hr);
		}
		return false;
	}
	g_fail_run = 0;
	if (g_fallback)
	{
		g_fallback = false;
		g_fresh = true;
		snprintf(g_why, sizeof(g_why), "%s", "raw (DirectInput): the mouse's own counts, no pointer acceleration, nothing lost to the game's re-centring");
		wlog(lvl::info, "Camera: the raw mouse reads again; mouse look uses it again.");
	}
	++g_reads;
	if (g_fresh)
	{
		g_fresh = false; // what piled up before (overlay open, a hand-back) is dropped
		return true;
	}
	dx = (float)st.lX, dy = (float)st.lY;
	return true;
}
static void stop()
{
	if (g_dev)
	{
		g_dev->Unacquire();
		g_dev->Release();
		g_dev = nullptr;
	}
	if (g_di)
		g_di->Release(), g_di = nullptr;
}
} // namespace rawm
const char *cam_mouse_source() { return rawm::g_why; }

// the game's own mouse delta (MouseNode::GetDeltaMSG 0x4CE0A9): (+0x14 - +0x1C, +0x18 - +0x20) of [0xD91D04]
static bool mouse_delta(float &dx, float &dy)
{
	const uintptr_t m = rdp(game::kMouseDev);
	int32_t v[4];
	dx = dy = 0.0f;
	if (!m || !rd(m + game::kMouse_X, v))
		return false;
	const int32_t x = v[0] - v[2], y = v[1] - v[3];
	if (x < -4000 || x > 4000 || y < -4000 || y > 4000)
		return false;
	dx = (float)x, dy = (float)y;
	return true;
}

// build 13: photo mode and first person read the mouse here: raw counts when DirectInput runs, else the game's cursor delta
static void look_delta(float &dx, float &dy)
{
	g_cs.look_raw = rawm::read(dx, dy);
	if (!g_cs.look_raw)
		mouse_delta(dx, dy);
}

static float frame_dt()
{
	static LARGE_INTEGER last = {}, freq = {};
	LARGE_INTEGER q;
	if (!freq.QuadPart)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&q);
	const double qdt = last.QuadPart && freq.QuadPart ? (double)(q.QuadPart - last.QuadPart) / (double)freq.QuadPart : 0.0;
	last = q;
	float dt = rdf(game::kRealDt);
	if (!isfinite(dt) || dt < 0.0f)
		dt = (float)qdt;
	return cam::clampf(dt, 0.0f, 0.1f);
}

static const char *cam_reason_off(const Status &s)
{
	if (s.loading)
		return "a level is loading";
	if (!s.level_loaded || !s.clm)
		return "no level running";
	if (s.game_mode == game::kGameModeCoop)
		return "co-op (two viewports, the game keeps normal speed)";
	if (s.game_mode != 1 && s.game_mode != 2)
		return "not in a single-player level";
	return nullptr;
}

static bool cam_hook_ready(char *why, size_t n)
{
	if (!g_cam_feat_ok)
		return snprintf(why, n, "camera features %s", g_cam_feat_msg), false;
	if (!g_eng_hook && !eng_hook_install())
		return snprintf(why, n, "%s", g_tp_feat_msg[0] && strcmp(g_tp_feat_msg, "ok") ? g_tp_feat_msg : "the SceneNode::Update hook (slot 0x9FD310) is not available"), false;
	return true;
}

static void photo_refused(const char *why)
{
	snprintf(g_photo_msg, sizeof(g_photo_msg), "Photo mode: refused (%s).", why);
	g_photo_msg_level = 1;
	wlog(lvl::warn, "Photo mode: refused (%s).", why);
}
static void fp_refused(const char *why)
{
	snprintf(g_fp_msg, sizeof(g_fp_msg), "First person: refused (%s).", why);
	g_fp_msg_level = 1;
	wlog(lvl::warn, "First person: refused (%s).", why);
}

static void photo_request_stop(const char *why)
{
	if (g_photo_st == CamSt::off || g_photo_st == CamSt::stopping)
		return;
	EnterCriticalSection(&g_cam_lock);
	g_cs.photo_req = 2;
	LeaveCriticalSection(&g_cam_lock);
	g_photo_st = CamSt::stopping;
	if (why)
		wlog(lvl::info, "Photo mode: switching off (%s).", why);
}
static void fp_request_stop(const char *why)
{
	if (g_fp_st == CamSt::off || g_fp_st == CamSt::stopping)
		return;
	EnterCriticalSection(&g_cam_lock);
	g_cs.fp_req = 2;
	LeaveCriticalSection(&g_cam_lock);
	g_fp_st = CamSt::stopping;
	if (why)
		wlog(lvl::info, "First person: switching off (%s).", why);
}

static void photo_toggle(const Status &s)
{
	if (g_photo_st == CamSt::on || g_photo_st == CamSt::starting)
		return photo_request_stop(nullptr);
	if (g_photo_st == CamSt::stopping)
		return;
	char why[300];
	if (!g_want.photo_allow)
		return photo_refused("tick 'Allow photo mode' first");
	if (pg_fly_active())
		return photo_refused("noclip / fly is on and uses the same keys (turn it off first)");
	if (const char *r = cam_reason_off(s))
		return photo_refused(r);
	if (g_fp_st != CamSt::off)
		return photo_refused("first person is on (turn it off first)");
	if (!cam_hook_ready(why, sizeof(why)))
		return photo_refused(why);
	float m[16];
	if (!cam_matrix(scene_cam(game::kScene_ViewCam), m))
		return photo_refused("no sane view camera (SceneNode +0x294)");
	EnterCriticalSection(&g_cam_lock);
	g_cs.photo_req = 1;
	g_cs.hide_hud = g_want.photo_hide_hud, g_cs.hide_subs = g_want.photo_hide_subs;
	g_cs.hide_player = g_want.photo_hide_player, g_cs.hide_partner = g_want.photo_hide_partner;
	LeaveCriticalSection(&g_cam_lock);
	g_photo_st = CamSt::starting;
	g_photo_set_freeze = false;
	if (g_want.photo_freeze && !g_want.freeze_now)
	{
		g_want.freeze_now = true;
		g_photo_set_freeze = true;
	}
	memset(g_key_prev, 0, sizeof(g_key_prev));
	snprintf(g_photo_msg, sizeof(g_photo_msg), "Photo mode: starting...");
	g_photo_msg_level = 0;
}

static void fp_toggle(const Status &s)
{
	if (g_fp_st == CamSt::on || g_fp_st == CamSt::starting)
		return fp_request_stop(nullptr);
	if (g_fp_st == CamSt::stopping)
		return;
	char why[300];
	if (!g_want.fp_allow)
		return fp_refused("tick 'Allow first person' first");
	if (const char *r = cam_reason_off(s))
		return fp_refused(r);
	if (g_photo_st != CamSt::off)
		return fp_refused("photo mode is on (turn it off first)");
	if (!cam_hook_ready(why, sizeof(why)))
		return fp_refused(why);
	EnterCriticalSection(&g_cam_lock);
	g_cs.fp_req = 1;
	LeaveCriticalSection(&g_cam_lock);
	g_fp_st = CamSt::starting;
	g_fp_handed_logged = nullptr;
	g_fp_handed_was = false;
	snprintf(g_fp_msg, sizeof(g_fp_msg), "First person: starting...");
	g_fp_msg_level = 0;
}

// photo mode input (overlay closed, game window in front): keys / the game's mouse delta / pad -> the pose
static void photo_input(float dt)
{
	CamShared &c = g_cs;
	const Settings &w = g_want;
	float dx = 0, dy = 0;
	look_delta(dx, dy);
	const PadState p = pad_read();
	const uint16_t pb = p.ok ? p.buttons : 0, pe = (uint16_t)(pb & ~g_pad_prev);
	g_pad_prev = pb;
	// 0.2.0-preview16: the physics gun in photo mode (its box ticked): left click grabs / drops, right click throws; aimed at the screen
	// centre from the photo camera (the physics group reads the camera the game last drew with)
	const bool lb = key_edge(VK_LBUTTON), rb = key_edge(VK_RBUTTON);
	if (w.pg_gun && lb)
		InterlockedExchange(&g_pg_btn_grab, 1);
	if (w.pg_gun && rb)
		InterlockedExchange(&g_pg_btn_throw, 1);
	const float mrad = w.photo_mouse * 0.001f;
	const float inv = w.photo_invert_y ? 1.0f : -1.0f;
	float rollin = (key_down('E') ? 1.0f : 0.0f) - (key_down('Q') ? 1.0f : 0.0f) + ((pb & XB_RB) ? 1.0f : 0.0f) - ((pb & XB_LB) ? 1.0f : 0.0f);
	// 0.2.0-preview22: middle mouse button held while the gun holds something: the mouse turns the held body (left / right about the
	// vertical, up / down tips it), Q / E roll it, W / S pull it closer / push it away; the camera does not turn, roll or move forward
	// meanwhile
	const bool manip = w.pg_gun && g_pg_gun_held_view && key_down(VK_MBUTTON);
	float ws = (key_down('W') ? 1.0f : 0.0f) - (key_down('S') ? 1.0f : 0.0f);
	if (manip)
	{
		pg_gun_turn(dx * mrad, inv * dy * mrad, rollin * 1.5f * dt, ws * 3.0f * dt);
		dx = dy = 0.0f;
		rollin = 0.0f;
		ws = 0.0f;
	}
	c.yaw = cam::wrap_pi(c.yaw + dx * mrad + p.rx * w.photo_stick * dt);
	c.pitch = cam::clampf(c.pitch + inv * dy * mrad - inv * p.ry * w.photo_stick * dt, -1.55f, 1.55f);
	c.roll = cam::wrap_pi(c.roll + rollin * 1.0f * dt);
	// field of view: 1 degree per press (+ / - or D-pad), repeating every 50 ms after 0.4 s held
	const bool plus = key_down(VK_OEM_PLUS) || key_down(VK_ADD) || (pb & XB_UP), minus = key_down(VK_OEM_MINUS) || key_down(VK_SUBTRACT) || (pb & XB_DOWN);
	const bool pe_plus = key_edge(VK_OEM_PLUS) | key_edge(VK_ADD) | ((pe & XB_UP) != 0), pe_minus = key_edge(VK_OEM_MINUS) | key_edge(VK_SUBTRACT) | ((pe & XB_DOWN) != 0);
	const ULONGLONG now = GetTickCount64();
	int steps = (pe_plus ? -1 : 0) + (pe_minus ? 1 : 0); // '+' zooms in (smaller field of view)
	if (pe_plus || pe_minus)
		g_fov_hold_at = now + 400;
	else if ((plus || minus) && g_fov_hold_at && now >= g_fov_hold_at)
	{
		steps = plus ? -1 : 1;
		g_fov_hold_at = now + 50;
	}
	else if (!plus && !minus)
		g_fov_hold_at = 0;
	c.fov = cam::clampf(c.fov + (float)steps, 5.0f, 120.0f);
	if (key_edge('R') || (pe & XB_Y))
		c.roll = 0.0f, c.fov = c.start_fov;
	if (key_edge(VK_BACK) || (pe & XB_BACK))
	{
		memcpy(c.pos, c.start_pos, sizeof(c.pos));
		c.yaw = c.start_yaw, c.pitch = c.start_pitch, c.roll = 0.0f, c.fov = c.start_fov;
	}
	float fwdin = ws + p.ly;
	float side = (key_down('D') ? 1.0f : 0.0f) - (key_down('A') ? 1.0f : 0.0f) + p.lx;
	float up = (key_down(VK_SPACE) ? 1.0f : 0.0f) - (key_down('C') ? 1.0f : 0.0f) + p.rt - p.lt;
	float mult = 1.0f;
	if (key_down(VK_SHIFT) || (pb & XB_A))
		mult = 4.0f;
	else if (key_down(VK_MENU) || (pb & XB_X))
		mult = 0.25f;
	const cam::M3 b = cam::basis(c.yaw, c.pitch, 0.0f);
	const float sp = w.photo_speed * mult * dt;
	for (int i = 0; i < 3; ++i)
		c.pos[i] += sp * (fwdin * b.r[2][i] + side * b.r[0][i] + (i == 1 ? up : 0.0f));
}

static void fp_input(float dt)
{
	CamShared &c = g_cs;
	const Settings &w = g_want;
	float dx = 0, dy = 0;
	look_delta(dx, dy);
	const PadState p = pad_read();
	const float mrad = w.fp_mouse * 0.001f;
	const bool stick = p.ok && p.lt < 0.5f; // the right stick looks only while the left trigger is not held
	const float sx = stick ? p.rx : 0.0f, sy = stick ? p.ry : 0.0f;
	const float yd = dx * mrad + sx * w.fp_stick * dt;
	if (c.fp_mode == 2 && !c.look_raw)
		; // the game's camera turns the view (its own mouse / stick handling); only the pitch is the add-on's
	else if (c.fp_mode == 2)
	{
		if (!c.fp_sync_yaw) // build 13: raw mouse: the add-on turns the view and steers the game camera to it (frame hook)
			c.look_yaw = cam::wrap_pi(c.look_yaw + yd);
	}
	else if (c.fp_mode == 1)
		c.look_yaw = cam::wrap_pi(c.look_yaw + yd);
	else
	{
		const float lim = w.fp_yaw_limit * cam::kPi / 180.0f;
		c.look_yaw_off = c.look_yaw_off + yd;
		if (lim > 0.0f)
			c.look_yaw_off = cam::clampf(c.look_yaw_off, -lim, lim);
		else
			c.look_yaw_off = cam::wrap_pi(c.look_yaw_off);
	}
	c.look_pitch = cam::clampf(c.look_pitch - dy * mrad + sy * w.fp_stick * dt, -1.4f, 1.4f);
}

// ---------------------------------------------------------------- 'present'-time features: shake / recoil / roll, finisher cuts, distance
struct RollSave { uintptr_t mod; int32_t val; };
static RollSave g_roll_saved[8];
static int g_roll_n = 0;
LONG g_shake_cleared = 0, g_recoil_cleared = 0, g_roll_cleared = 0;
int g_cut_held = 0;
LONG g_cut_seen_active = 0;
static LONG g_cut_writes = 0, g_cut_seen_logged = 0;
static bool g_cut_was_active[2] = {};
static uintptr_t g_cut_cams[2] = {};
static bool g_cut_logged_on = false;

static void effects_apply(const Status &s)
{
	const Settings &h = g_have;
	if (!s.clm || s.loading)
		return;
	for (int i = 0; i < 2; ++i)
	{
		const Hero &hr = s.hero[i];
		if (!hr.found || !hr.human)
			continue;
		const uintptr_t cc = hero_cc(hr.entity);
		if (!cc)
			continue;
		const uintptr_t M = rdp(members_of(cc) + game::kCC_Modifiers);
		const bool on[3] = { h.shake_off, h.roll_off, h.recoil_off };
		for (int k = 0; k < 3; ++k)
		{
			if (!on[k])
				continue;
			const uintptr_t m = list_at(M, k);
			if (!m || !derives_from(m, game::kClassCameraModifierBase))
				continue;
			const uintptr_t a = members_of(m) + game::kCB_IsActive;
			int32_t v = 0;
			if (!rd(a, v))
				continue;
			if (k == game::kModHealth)
			{
				bool known = false;
				for (int j = 0; j < g_roll_n; ++j)
					known |= g_roll_saved[j].mod == m;
				if (!known)
				{
					if (g_roll_n == 8)
						memmove(g_roll_saved, g_roll_saved + 1, sizeof(RollSave) * 7), --g_roll_n;
					g_roll_saved[g_roll_n++] = { m, v };
				}
			}
			if (v != 0 && wr<int32_t>(a, 0))
				++(k == 0 ? g_shake_cleared : k == 1 ? g_roll_cleared : g_recoil_cleared);
		}
	}
}

static int roll_restore(const Status &s)
{
	int n = 0;
	for (int i = 0; i < 2; ++i)
	{
		const Hero &hr = s.hero[i];
		const uintptr_t cc = hr.found && hr.human ? hero_cc(hr.entity) : 0;
		const uintptr_t m = cc ? list_at(rdp(members_of(cc) + game::kCC_Modifiers), game::kModHealth) : 0;
		if (!m)
			continue;
		for (int j = 0; j < g_roll_n; ++j)
			if (g_roll_saved[j].mod == m && rd32(members_of(m) + game::kCB_IsActive, -1) == 0 && g_roll_saved[j].val != 0 &&
				wr<int32_t>(members_of(m) + game::kCB_IsActive, g_roll_saved[j].val))
				++n;
	}
	g_roll_n = 0;
	return n;
}

static uintptr_t cut_cam_of(uintptr_t cc)
{
	const uintptr_t cut = list_at(rdp(members_of(cc) + game::kCC_Cameras), game::kCamTypeCuts);
	if (!cut || !derives_from(cut, game::kClassCameraBase))
		return 0;
	const float f = rdf(members_of(cut) + game::kCut_CoopFov);
	return f >= 1.0f && f <= 179.0f ? cut : 0;
}

static void cuts_apply(const Status &s)
{
	g_cut_held = 0;
	if (!s.clm || s.loading || (s.game_mode != 1 && s.game_mode != 2))
		return;
	for (int i = 0; i < 2; ++i)
	{
		const Hero &hr = s.hero[i];
		const uintptr_t cut = hr.found && hr.human ? cut_cam_of(hero_cc(hr.entity)) : 0;
		g_cut_cams[i] = cut;
		if (!cut)
			continue;
		const uintptr_t m = members_of(cut);
		if (rd32(m + game::kCut_ForceInvalid, -1) != 1 && wr<int32_t>(m + game::kCut_ForceInvalid, 1))
			++g_cut_writes;
		++g_cut_held;
		const bool act = rd32(m + game::kCB_IsActive) == 1;
		if (act && !g_cut_was_active[i])
			++g_cut_seen_active;
		g_cut_was_active[i] = act;
	}
}

// off: the flag back to 0 once, on the cut cameras found through the heroes now (fresh pointers, never a stored one)
static int cuts_undo(const Status &s)
{
	int n = 0;
	for (int i = 0; i < 2; ++i)
	{
		const Hero &hr = s.hero[i];
		const uintptr_t cut = s.clm && hr.found && hr.human ? cut_cam_of(hero_cc(hr.entity)) : 0;
		const uintptr_t m = cut ? members_of(cut) : 0;
		if (m && rd32(m + game::kCut_ForceInvalid, 0) == 1 && wr<int32_t>(m + game::kCut_ForceInvalid, 0))
			++n;
		g_cut_cams[i] = 0;
		g_cut_was_active[i] = false;
	}
	return n;
}

// distance (experimental): the character camera's database items (exploration mode) scaled from the game's own value
static cam::DistEntry g_dist[128];
int g_dist_n = 0, g_dist_cams = 0;
static float g_dist_applied_mul = 0.0f;
static ULONGLONG g_dist_change_at = 0;
static bool g_dist_pending = false;

static int dist_scan(const Status &s, float mul, bool undo)
{
	int done = 0;
	g_dist_cams = 0;
	for (int j = 0; j < g_dist_n; ++j)
		g_dist[j].seen = false;
	for (int i = 0; i < 2; ++i)
	{
		const Hero &hr = s.hero[i];
		const uintptr_t cc = hr.found && hr.human ? hero_cc(hr.entity) : 0;
		const uintptr_t ch = cc ? list_at(rdp(members_of(cc) + game::kCC_Cameras), 0) : 0;
		if (!ch || !derives_from(ch, game::kClassCharacterCamera))
			continue;
		const uintptr_t smm = members_of(rdp(members_of(ch) + game::kChCam_StateMgr));
		if (!smm)
			continue;
		++g_dist_cams;
		uintptr_t outer[64];
		const int no = tlist_read(rdp(smm + game::kSM_DbTable), game::kGroupListTI, outer, 64);
		for (int o = 0; o < no; ++o)
		{
			uintptr_t items[64];
			const int ni = list_read(outer[o], items, 64);
			for (int k = 0; k < ni; ++k)
			{
				const uintptr_t it = items[k], im = members_of(it);
				float cur = 0;
				if (!im || rd32(im + game::kDBI_HasDist) == 0 || !rd(im + game::kDBI_Dist, cur) || !sane_float(cur, 1000.0f))
					continue;
				int e = -1;
				for (int j = 0; j < g_dist_n && e < 0; ++j)
					if (g_dist[j].item == it)
						e = j;
				if (undo)
				{
					float back = 0;
					if (e >= 0 && cam::dist_restore(g_dist[e], cur, back) && wr<float>(im + game::kDBI_Dist, back))
						++done;
					continue;
				}
				if (e < 0)
				{
					if (g_dist_n >= 128)
						continue;
					e = g_dist_n++;
					g_dist[e] = { it, cur, 0.0f, false };
				}
				g_dist[e].seen = true;
				const float v = cam::dist_value(g_dist[e], cur, mul);
				if (!cam::same_bits(cur, v))
					wr<float>(im + game::kDBI_Dist, v);
				++done;
			}
		}
		// the running state follows at once: nDistance = orig(current item) x mul; _nactualdistance eases to it by itself
		const uintptr_t cur_item = rdp(smm + game::kSM_CurItem);
		const uintptr_t st = rdp(rdp(smm + game::kSM_State) + 4);
		for (int j = 0; j < g_dist_n && st; ++j)
			if (g_dist[j].item == cur_item)
				wr<float>(st + game::kCS_Dist, g_dist[j].orig * (undo ? 1.0f : mul));
	}
	if (undo)
		g_dist_n = 0;
	else
	{
		int k = 0; // entries of a level that is gone are dropped
		for (int j = 0; j < g_dist_n; ++j)
			if (g_dist[j].seen)
				g_dist[k++] = g_dist[j];
		g_dist_n = k;
	}
	return done;
}

// ---------------------------------------------------------------- probes ('present' side)
static const char *const kProbeName[P_COUNT] = { "cam_frame", "cam_fp_head", "cam_photo_check", "cam_move_basis", "cam_cut_events" };
const char *const kProbeLabel[P_COUNT] = {
	"P1 cam_frame: camera objects and writers (300 frames, pre and post)",
	"P2 cam_fp_head: eye point / head bone of both heroes (120 frames)",
	"P3 cam_photo_check: HUD, subtitle and lock state while photo mode is on (1 line/s, 60 lines)",
	"P4 cam_move_basis: movement basis while first person is on (600 lines)",
	"P5 cam_cut_events: finisher cuts, slow motion, shake flags (on every change, until switched off)" };
bool g_probe_want[P_COUNT];  // the checkboxes (session only, never saved)
bool g_probe_run[P_COUNT];
probe::File g_probe_file[P_COUNT];
static ULONGLONG g_p3_next = 0;
static char g_p5_last[1200] = "";

static void probe_finish(int i, const char *why)
{
	if (!g_probe_run[i])
		return;
	g_probe_run[i] = false;
	g_probe_want[i] = false;
	if (i == P_FRAME || i == P_HEAD)
	{
		EnterCriticalSection(&g_cam_lock);
		(i == P_FRAME ? g_cs.p1_left : g_cs.p2_left) = 0;
		LeaveCriticalSection(&g_cam_lock);
	}
	const int n = g_probe_file[i].lines;
	probe::close(g_probe_file[i]);
	if (why)
		wlog(lvl::info, "Probe %s: finished, %d lines, file %s (%s).", kProbeName[i], n, g_probe_file[i].last8, why);
	else
		wlog(lvl::info, "Probe %s: finished, %d lines, file %s.", kProbeName[i], n, g_probe_file[i].last8);
}

static void probe_start(int i)
{
	char err[400] = "", hdr[600];
	char why[300];
	if ((i == P_FRAME || i == P_HEAD) && !cam_hook_ready(why, sizeof(why)))
	{
		g_probe_want[i] = false;
		wlog(lvl::warn, "Probe %s: not started (%s).", kProbeName[i], why);
		return;
	}
	snprintf(hdr, sizeof(hdr), "# Watchmen Menu " WM_VERSION " probe %s - read only (game memory is only read%s). %s\r\n# frame = [0xE14320]; "
		"floats %%.4f; pointers hex; -1 / nan = not readable.", kProbeName[i], i == P_HEAD ? "; the head bone query is the game's own getter" : "",
		kProbeLabel[i]);
	if (!probe::open(g_probe_file[i], g_addon_module, kProbeName[i], i == P_FRAME ? 602 : i == P_HEAD ? 121 : i == P_PHOTO ? 60 : i == P_MOVE ? 600 : 5000,
		hdr, err, sizeof(err)))
	{
		g_probe_want[i] = false;
		wlog(lvl::warn, "Probe %s: not started (%s).", kProbeName[i], err);
		return;
	}
	g_probe_run[i] = true;
	if (i == P_FRAME || i == P_HEAD)
	{
		EnterCriticalSection(&g_cam_lock);
		if (i == P_FRAME)
			g_cs.p1_left = 300, g_p1_r = g_p1_w;
		else
			g_cs.p2_left = 120, g_p2_r = g_p2_w;
		LeaveCriticalSection(&g_cam_lock);
	}
	g_p3_next = 0;
	g_p5_last[0] = 0;
	static const char *const what[P_COUNT] = { "300 frames; walk, fight with a pad, a cutscene, a finisher", "120 frames; both heroes",
		"while photo mode is on; note whether shadows of hidden characters stay", "while first person is on; walk and turn the view",
		"until switched off; play the finishers" };
	wlog(lvl::info, "Probe %s: started (%s).", kProbeName[i], what[i]);
}

static void p1_write(const P1Snap &s)
{
	probe::File &f = g_probe_file[P_FRAME];
	char b[3600];
	int n = snprintf(b, sizeof(b), "phase=%s f=%d tid=%lu present_tid=%lu rdt=%.4f gdt=%.4f m2dc=%.4f m2e0=%.4f ed2d4=%d foreign=%ld wrote_ovr=%d "
		"view=%08X(%s) game=%08X(%s) add1=%08X(%s) add2=%08X add3=%08X master58=%08X vpos=%.4f,%.4f,%.4f vrow0=%.4f,%.4f,%.4f vrow2=%.4f,%.4f,%.4f "
		"vfov=%.4f vnear=%.4f vfar=%.4f vw=%.4f vfly=%u mouse=%d,%d,%d,%d,%d locked=%u", s.phase ? "post" : "pre", s.frame, (unsigned long)s.tid,
		(unsigned long)g_cam_tid_present, s.rdt, s.gdt, s.m2dc, s.m2e0, s.ed2d4, (long)s.foreign, (int)s.wrote, s.cams[0], s.tname[0], s.cams[1], s.tname[1],
		s.cams[2], s.tname[2], s.cams[3], s.cams[4], s.master58, s.vpos[0], s.vpos[1], s.vpos[2], s.vrow0[0], s.vrow0[1], s.vrow0[2], s.vrow2[0], s.vrow2[1],
		s.vrow2[2], s.vfov, s.vnear, s.vfar, s.vw, s.vfly, s.mouse[0], s.mouse[1], s.mouse[2], s.mouse[3], s.mouse[4], s.mlocked);
	for (int i = 0; i < s.nh && n > 0 && n < (int)sizeof(b); ++i)
	{
		const P1Hero &h = s.h[i];
		float hd = NAN;
		if (cam::quat_sane(h.cd_q))
		{
			const cam::M3 m = cam::quat_to_mat(h.cd_q);
			hd = atan2f(m.r[2][0], m.r[2][2]);
		}
		n += snprintf(b + n, sizeof(b) - n, " | h%d ent=%08X cc=%08X isview=%u cd_pos=%.4f,%.4f,%.4f cd_q=%.4f,%.4f,%.4f,%.4f cd_fov=%.4f cd_heading=%.4f "
			"active=%d cams=", i, h.ent, h.cc, h.is_view, h.cd_pos[0], h.cd_pos[1], h.cd_pos[2], h.cd_q[0], h.cd_q[1], h.cd_q[2], h.cd_q[3], h.cd_fov, hd,
			h.active);
		for (int k = 0; k < 7 && n > 0 && n < (int)sizeof(b); ++k)
			n += snprintf(b + n, sizeof(b) - n, "%s%08X:%d", k ? "," : "", h.cams[k], h.cam_on[k]);
		if (n > 0 && n < (int)sizeof(b))
			n += snprintf(b + n, sizeof(b) - n, " mods=%u,%u,%u shake_n=%d input_en=%d chcam=%08X actual_dist=%.4f req_mode=%d run_mode=%d st_fov=%.4f "
				"st_dist=%.4f st_pitch=%.4f st_yaw=%.4f st_pmax=%.4f st_pmin=%.4f yaw_minus_nyaw=%.4f curdb=%08X props=%08X,%08X dw=", h.mod_on[0], h.mod_on[1],
				h.mod_on[2], h.shake_n, h.input_en, h.chcam, h.actual_dist, h.req_mode, h.run_mode, h.st[0], h.st[1], h.st[2], h.st[3], h.st[4], h.st[5],
				cam::wrap_pi(hd - h.st[3]), h.curdb, h.props_list[0], h.props_list[1]);
		for (int k = 0; k < 8 && n > 0 && n < (int)sizeof(b); ++k)
			n += snprintf(b + n, sizeof(b) - n, "%s%08X/%08X", k ? "," : "", h.props_dw[k], h.props_x4[k]);
		if (n > 0 && n < (int)sizeof(b))
			n += snprintf(b + n, sizeof(b) - n, " pc_input=%d pc_locks=%d pc_olddir=%.4f,%.4f,%.4f phys=%d face=%.4f move=%.4f", h.pc_input, h.pc_locks,
				h.pc_dir[0], h.pc_dir[1], h.pc_dir[2], h.phys, h.face, h.move);
	}
	if (!probe::line(f, "%s", b))
		probe_finish(P_FRAME, nullptr);
}

static void p2_write(const P2Snap &s)
{
	probe::File &f = g_probe_file[P_HEAD];
	char b[2000];
	int n = snprintf(b, sizeof(b), "f=%d tid=%lu", s.frame, (unsigned long)s.tid);
	for (int i = 0; i < s.nh && n > 0 && n < (int)sizeof(b); ++i)
	{
		const P2Hero &h = s.h[i];
		n += snprintf(b + n, sizeof(b) - n, " | h%d ent=%08X human=%u root=%.4f,%.4f,%.4f face=%.4f visual=%08X headctrl=%08X headchar=%08X vis=%u,%u,%u",
			i, h.ent, h.human, h.root[0], h.root[1], h.root[2], h.face, h.visual, h.headctrl, h.headchar, h.vis[0], h.vis[1], h.vis[2]);
		static const char *const bn[3] = { "head", "neck", "pivot" };
		for (int k = 0; k < 3 && n > 0 && n < (int)sizeof(b); ++k)
			n += snprintf(b + n, sizeof(b) - n, " %s=%u:%.4f,%.4f,%.4f(dy %.4f)", bn[k], h.b[k].ok, h.b[k].v[0], h.b[k].v[1], h.b[k].v[2], h.b[k].v[1] - h.root[1]);
	}
	if (!probe::line(f, "%s", b))
		probe_finish(P_HEAD, nullptr);
}

static void node_flags(uintptr_t node, char *out, size_t n)
{
	uint8_t en = 9, fl = 9;
	uint32_t flags = 0;
	if (node && rd(node + game::kNode_Enabled, en) && rd(node + game::kNode_Flags, flags))
		fl = (uint8_t)(flags & 1);
	snprintf(out, n, "%08X:en%u/eff%u", (unsigned)node, en, fl);
}

static bool list_has(uintptr_t list, uintptr_t v, int &count)
{
	uintptr_t k[32];
	count = list_read(list, k, 32);
	return in_array(k, count, v);
}

static void p3_write(const Status &s)
{
	probe::File &f = g_probe_file[P_PHOTO];
	const uintptr_t key = cam_key(), pmm = members_of(player_manager());
	int nh = 0, ns = 0;
	const bool kh = pmm && list_has(rdp(pmm + game::kPM_HudDisable), key, nh), ks = pmm && list_has(rdp(pmm + game::kPM_SubDisable), key, ns);
	char b[2600], t[96];
	int n = snprintf(b, sizeof(b), "f=%d photo=%d key=%08X hud_requesters=%d(ours %d) sub_requesters=%d(ours %d)", rd32(game::kFrameCounter, -1),
		(int)g_photo_st, (unsigned)key, nh, (int)kh, ns, (int)ks);
	uintptr_t pcs[4];
	const int npc = pmm ? list_read(rdp(pmm + game::kPM_PlayerCtrls), pcs, 4) : 0;
	for (int i = 0; i < npc && n > 0 && n < (int)sizeof(b); ++i)
	{
		const uintptr_t pcm = members_of(pcs[i]);
		n += snprintf(b + n, sizeof(b) - n, " | pc%d=%08X input=%d", i, (unsigned)pcs[i], rd32(pcm + game::kPC_InputActive, -1));
		static const uint32_t hoffs[3] = { game::kPC_SingleHud, game::kPC_CoopHud, game::kPC_PlayerHud };
		static const char *const hn[3] = { "single", "coop", "playerhud" };
		for (int k = 0; k < 3 && n > 0 && n < (int)sizeof(b); ++k)
		{
			node_flags(rdp(pcm + hoffs[k]), t, sizeof(t));
			n += snprintf(b + n, sizeof(b) - n, " %s=%s", hn[k], t);
		}
		node_flags(rdp(members_of(rdp(pcm + game::kPC_PlayerHud)) + game::kHUD_Tutorial), t, sizeof(t));
		if (n > 0 && n < (int)sizeof(b))
			n += snprintf(b + n, sizeof(b) - n, " tutorial=%s locks=", t);
		uintptr_t k[16];
		const int nk = list_read(rdp(pcm + game::kPC_LockRequesters), k, 16);
		for (int j = 0; j < nk && n > 0 && n < (int)sizeof(b); ++j)
			n += snprintf(b + n, sizeof(b) - n, "%s%08X%s", j ? "," : "", (unsigned)k[j], k[j] == key ? "(ours)" : "");
	}
	const uintptr_t plm = members_of(key);
	node_flags(plm ? rdp(plm + game::kPLib_Subtitles) : 0, t, sizeof(t));
	if (n > 0 && n < (int)sizeof(b))
		n += snprintf(b + n, sizeof(b) - n, " | subtitles=%s", t);
	node_flags(plm ? rdp(plm + game::kPLib_BossHud) : 0, t, sizeof(t));
	if (n > 0 && n < (int)sizeof(b))
		n += snprintf(b + n, sizeof(b) - n, " bosshud=%s hidden=", t);
	for (int i = 0; i < g_vis_n && n > 0 && n < (int)sizeof(b); ++i)
		n += snprintf(b + n, sizeof(b) - n, "%s%08X:%d(was %u)", i ? "," : "", (unsigned)g_vis[i].node, rd32(g_vis[i].node + game::kNode_Visible, -1) & 0xFF,
			g_vis[i].was);
	const uintptr_t m = rdp(game::kMouseDev);
	uint8_t ml = 9;
	if (m)
		rd(m + game::kMouse_Locked, ml);
	if (n > 0 && n < (int)sizeof(b))
		n += snprintf(b + n, sizeof(b) - n, " mouse_locked=%u", ml);
	(void)s;
	if (!probe::line(f, "%s", b))
		probe_finish(P_PHOTO, "60 lines written");
}

static void p4_write(const Status &s)
{
	probe::File &f = g_probe_file[P_MOVE];
	const uintptr_t hero = g_cs.fp_hero;
	const uintptr_t cc = hero_cc(hero);
	float p[3], q[4], fov = 0, gh = NAN, od[3] = { NAN, NAN, NAN };
	if (cc && cur_cameradata(cc, p, q, fov))
	{
		const cam::M3 m = cam::quat_to_mat(q);
		gh = atan2f(m.r[2][0], m.r[2][2]);
	}
	const uintptr_t pcm = members_of(hero_pctrl(hero));
	if (pcm)
		rd(pcm + game::kPC_OldCamDir, od);
	const uintptr_t ch = cc ? list_at(rdp(members_of(cc) + game::kCC_Cameras), 0) : 0;
	const uintptr_t smm = ch ? members_of(rdp(members_of(ch) + game::kChCam_StateMgr)) : 0;
	const uintptr_t st = smm ? rdp(rdp(smm + game::kSM_State) + 4) : 0;
	const PadState pad = pad_read();
	const int wasd = (key_down('W') ? 1 : 0) | (key_down('A') ? 2 : 0) | (key_down('S') ? 4 : 0) | (key_down('D') ? 8 : 0);
	const float ody = atan2f(od[0], od[2]);
	if (!probe::line(f, "f=%d fp=%d mode=%d steer=%d steered=%d handed=%s view_yaw=%.4f game_cam_heading=%.4f olddirplane=%.4f,%.4f,%.4f olddir_heading=%.4f "
		"diff_olddir_view=%.4f diff_olddir_game=%.4f face=%.4f move=%.4f nyaw=%.4f run_mode=%d stick=%.3f,%.3f wasd=%d", rd32(game::kFrameCounter, -1),
		(int)g_fp_st, g_cs.fp_mode, (int)g_cs.fp_steer, (int)g_cs.fp_steered, g_cs.fp_handed ? g_cs.fp_handed : "-", g_cs.view_yaw, gh, od[0], od[1], od[2],
		ody, cam::wrap_pi(ody - g_cs.view_yaw), cam::wrap_pi(ody - gh), rdf(members_of(hero) + game::kCR_FaceHeading),
		rdf(members_of(hero) + game::kCR_MoveHeading), st ? rdf(st + game::kCS_Yaw) : NAN, ch ? rd32(members_of(ch) + game::kChCam_RunMode, -1) : -1,
		pad.ok ? pad.lx : 0.0f, pad.ok ? pad.ly : 0.0f, wasd))
		probe_finish(P_MOVE, "600 lines written");
	(void)s;
}

static void p5_step(const Status &s)
{
	char b[1200];
	int n = 0;
	const uintptr_t scene = rdp(game::kSceneNode);
	n += snprintf(b + n, sizeof(b) - n, "m2dc=%.4f m2e0=%.4f rate=%d", rdf(scene + game::kScene_GameTimeMul), rdf(scene + game::kScene_EditorTimeMul),
		rd32(rdp(game::kPhysicsSystem) + game::kPS_RateHz, -1));
	for (int i = 0; i < 2 && n > 0 && n < (int)sizeof(b); ++i)
	{
		const Hero &hr = s.hero[i];
		const uintptr_t cc = hr.found && hr.human ? hero_cc(hr.entity) : 0;
		if (!cc)
			continue;
		const uintptr_t cut = list_at(rdp(members_of(cc) + game::kCC_Cameras), game::kCamTypeCuts), cm = members_of(cut);
		const uintptr_t cd = cm ? rdp(rdp(cm + game::kCut_CurData) + 4) : 0;
		const uintptr_t sh = list_at(rdp(members_of(cc) + game::kCC_Modifiers), game::kModShake);
		n += snprintf(b + n, sizeof(b) - n, " | h%d cut=%08X active=%d force_invalid=%d ignore_following=%d return_to_char=%d cut_timemul=%.4f cut_fov=%.4f "
			"shake=%d shake_n=%d type=%d", i, (unsigned)cut, rd32(cm + game::kCB_IsActive, -1), rd32(cm + game::kCut_ForceInvalid, -1),
			rd32(cm + game::kCut_IgnoreFollowing, -1), rd32(cm + game::kCut_ReturnToChar, -1), cd ? rdf(cd + game::kCutD_TimeMul) : NAN,
			cd ? rdf(cd + game::kCutD_Fov) : NAN, sh ? rd32(members_of(sh) + game::kCB_IsActive, -1) : -1,
			sh ? list_count(rdp(members_of(sh) + game::kShake_ListCount)) : -1, active_cam_type(cc));
	}
	if (n <= 0 || !strcmp(b, g_p5_last))
		return;
	snprintf(g_p5_last, sizeof(g_p5_last), "%s", b);
	if (!probe::line(g_probe_file[P_CUTS], "f=%d %s", rd32(game::kFrameCounter, -1), b))
		probe_finish(P_CUTS, "5000 lines written");
}

static void probes_present(const Status &s)
{
	for (int i = 0; i < P_COUNT; ++i)
	{
		if (g_probe_want[i] && !g_probe_run[i])
			probe_start(i);
		else if (!g_probe_want[i] && g_probe_run[i])
			probe_finish(i, "switched off");
	}
	// drain the hook rings
	while (g_p1_r < g_p1_w)
	{
		const P1Snap snap = g_p1_ring[g_p1_r % 32];
		++g_p1_r;
		if (g_probe_run[P_FRAME])
			p1_write(snap);
	}
	while (g_p2_r < g_p2_w)
	{
		const P2Snap snap = g_p2_ring[g_p2_r % 16];
		++g_p2_r;
		if (g_probe_run[P_HEAD])
			p2_write(snap);
	}
	if (g_probe_run[P_FRAME] && g_cs.p1_left == 0 && g_p1_r == g_p1_w)
		probe_finish(P_FRAME, nullptr);
	if (g_probe_run[P_HEAD] && g_cs.p2_left == 0 && g_p2_r == g_p2_w)
		probe_finish(P_HEAD, nullptr);
	const ULONGLONG now = GetTickCount64();
	if (g_probe_run[P_PHOTO] && g_photo_st == CamSt::on && now >= g_p3_next)
	{
		g_p3_next = now + 1000;
		p3_write(s);
	}
	if (g_probe_run[P_MOVE] && g_fp_st == CamSt::on)
		p4_write(s);
	if (g_probe_run[P_CUTS])
		p5_step(s);
}

static void probes_all_off(const char *why)
{
	for (int i = 0; i < P_COUNT; ++i)
	{
		g_probe_want[i] = false;
		probe_finish(i, why);
	}
}

// ---------------------------------------------------------------- 'present': everything of the group, once per frame
bool cam_photo_active() { return g_photo_st != CamSt::off; }

void cam_present(const Status &s)
{
	Settings &w = g_want, &h = g_have;
	g_cam_tid_present = GetCurrentThreadId();
	// clamp what the overlay / file may have set
	w.fov_mul = clampf(w.fov_mul, 0.6f, 1.6f, 1.0f);
	w.dist_mul = clampf(w.dist_mul, 0.5f, 2.0f, 1.0f);
	// 0.2.0-preview19: "Follow the game camera" is the only first-person mode (B16 in the game); the turn-with-the-character and
	// look-freely paths below are kept but no longer reachable from the menu or the settings file
	w.fp_mode = 2;
	w.fp_steer = false;
	// ---- options (log each change once)
	if (w.fov_on != h.fov_on || w.fov_cuts != h.fov_cuts)
	{
		h.fov_on = w.fov_on, h.fov_cuts = w.fov_cuts, h.fov_mul = w.fov_mul;
		wlog(lvl::info, "Gameplay camera FOV: x%.2f (%s%s).", h.fov_mul, h.fov_on ? "on" : "off", h.fov_on && h.fov_cuts ? ", also during finisher shots" : "");
		if (h.fov_on && !g_cam_feat_ok)
			wlog(lvl::warn, "Gameplay camera FOV: camera features %s; nothing is written.", g_cam_feat_msg);
		else if (h.fov_on)
		{
			char why[300];
			if (!cam_hook_ready(why, sizeof(why)))
				wlog(lvl::warn, "Gameplay camera FOV: %s; nothing is written.", why);
		}
	}
	if (w.fov_mul != h.fov_mul)
		h.fov_mul = w.fov_mul, g_cam_fov_dirty = true;
	if (g_cam_fov_dirty && !g_overlay_open)
	{
		g_cam_fov_dirty = false;
		wlog(lvl::info, "Gameplay camera FOV: x%.2f (%s).", h.fov_mul, h.fov_on ? "on" : "off");
	}
	if (w.shake_off != h.shake_off || w.recoil_off != h.recoil_off || w.roll_off != h.roll_off)
	{
		const bool roll_was = h.roll_off;
		h.shake_off = w.shake_off, h.recoil_off = w.recoil_off, h.roll_off = w.roll_off;
		int back = 0;
		if (roll_was && !h.roll_off)
			back = roll_restore(s);
		wlog(lvl::info, "Camera effects: shake %s, recoil %s, low-health roll %s%s.", h.shake_off ? "off" : "on", h.recoil_off ? "off" : "on",
			h.roll_off ? "off" : "on", back ? " (roll switched back on for the game)" : "");
	}
	if (w.cuts_off != h.cuts_off)
	{
		h.cuts_off = w.cuts_off;
		if (!h.cuts_off)
		{
			const int n = cuts_undo(s);
			wlog(lvl::info, "Finisher camera: back (flag cleared on %d camera(s)).", n);
		}
		else
			g_cut_logged_on = false;
	}
	if (w.dist_on != h.dist_on || (w.dist_on && w.dist_mul != h.dist_mul))
	{
		const bool was = h.dist_on;
		h.dist_on = w.dist_on, h.dist_mul = w.dist_mul;
		if (!h.dist_on && was)
		{
			const int n = dist_scan(s, 1.0f, true);
			wlog(lvl::info, "Gameplay camera distance: off (%d entries restored).", n);
			g_dist_pending = false;
		}
		else if (h.dist_on)
		{
			g_dist_pending = true;
			g_dist_change_at = GetTickCount64() + (was ? 300 : 0);
		}
	}
	// the other boxes are read where used
	h.photo_allow = w.photo_allow, h.photo_hide_hud = w.photo_hide_hud, h.photo_hide_subs = w.photo_hide_subs, h.photo_hide_player = w.photo_hide_player;
	h.photo_hide_partner = w.photo_hide_partner, h.photo_freeze = w.photo_freeze, h.photo_speed = w.photo_speed, h.photo_mouse = w.photo_mouse;
	h.photo_stick = w.photo_stick, h.photo_invert_y = w.photo_invert_y, h.fp_allow = w.fp_allow, h.fp_mode = w.fp_mode, h.fp_steer = w.fp_steer;
	h.fp_fov = w.fp_fov, h.fp_up = w.fp_up, h.fp_fwd = w.fp_fwd, h.fp_near = w.fp_near, h.fp_hide_head = w.fp_hide_head, h.fp_smooth = w.fp_smooth;
	h.fp_mouse = w.fp_mouse, h.fp_stick = w.fp_stick, h.fp_yaw_limit = w.fp_yaw_limit;

	// ---- lifecycle: a new level, restarted scripts, loading, another game mode -> photo mode / first person off
	const bool level_changed = (g_cam_lsc && s.lsc != g_cam_lsc) || (g_cam_clm && s.clm != g_cam_clm);
	if (level_changed)
	{
		g_dist_pending = h.dist_on; // the new level's camera database gets the multiplier too
		g_dist_change_at = GetTickCount64() + 500;
		g_cut_cams[0] = g_cut_cams[1] = 0;
	}
	g_cam_lsc = s.lsc, g_cam_clm = s.clm;
	const char *off_why = cam_reason_off(s);
	if (level_changed && !off_why)
		off_why = "a new level or restarted scripts";
	if (cam_photo_active() && !off_why && !w.photo_allow)
		off_why = "'Allow photo mode' unticked";
	if (cam_photo_active() && off_why)
		photo_request_stop(off_why);
	const char *fp_off = cam_reason_off(s);
	if (level_changed && !fp_off)
		fp_off = "a new level or restarted scripts";
	if (g_fp_st != CamSt::off && !fp_off && !w.fp_allow)
		fp_off = "'Allow first person' unticked";
	if (g_fp_st != CamSt::off && fp_off)
		fp_request_stop(fp_off);

	// ---- buttons / hotkeys
	if (InterlockedExchange(&g_cam_btn_photo, 0))
		photo_toggle(s);
	if (InterlockedExchange(&g_cam_btn_fp, 0))
		fp_toggle(s);

	// build 13 raw mouse: started (or tried again) here, outside the camera lock (review NIT-5)
	if (g_photo_st == CamSt::on || g_fp_st == CamSt::on)
		rawm::start();

	// ---- hook results
	EnterCriticalSection(&g_cam_lock);
	CamShared &c = g_cs;
	c.fov_on = h.fov_on && g_cam_feat_ok && !s.loading && s.level_loaded;
	c.fov_cuts = h.fov_cuts, c.fov_mul = h.fov_mul;
	c.fp_mode = h.fp_mode, c.fp_steer = h.fp_steer, c.fp_hide_head = h.fp_hide_head;
	c.fp_fov = cam::clampf(h.fp_fov, 40.0f, 90.0f), c.fp_up = h.fp_up, c.fp_fwd = h.fp_fwd, c.fp_near = h.fp_near, c.fp_smooth = h.fp_smooth;
	const int pres = c.photo_result, fres = c.fp_result, ures = c.undo_result;
	const uint32_t udrop = c.undo_dropped;
	c.photo_result = c.fp_result = c.undo_result = 0;
	c.undo_dropped = 0;
	char pwhy[160], fwhy[160];
	snprintf(pwhy, sizeof(pwhy), "%s", c.photo_why);
	snprintf(fwhy, sizeof(fwhy), "%s", c.fp_why);
	const char *handed = c.fp_handed;
	const bool bone_tried = c.fp_bone_tried, bone_ok = c.fp_bone_ok;
	if (pres == 1)
	{
		g_photo_st = CamSt::on;
		snprintf(g_photo_msg, sizeof(g_photo_msg), "Photo mode is ON: WASD / mouse / pad; the hotkey or the button switches it off.%s",
			g_want.pg_gun ? " Physics gun: left click grabs / drops, right click throws." : "");
		g_photo_msg_level = 0;
		wlog(lvl::info, "Photo mode: ON (camera 0x%08X at %.2f %.2f %.2f, yaw %.1f, pitch %.1f, FOV %.1f; player locked%s%s).", (unsigned)c.photo_cam,
			c.pos[0], c.pos[1], c.pos[2], c.yaw * 57.29578f, c.pitch * 57.29578f, c.fov, c.photo_hud ? ", HUD hidden" : "", c.photo_subs ? ", subtitles hidden" : "");
		if (c.photo_hidden)
			wlog(lvl::info, "Photo mode: %d character(s) hidden.", c.photo_hidden);
	}
	else if (pres == -1)
	{
		g_photo_st = CamSt::off;
		LeaveCriticalSection(&g_cam_lock);
		photo_refused(pwhy);
		EnterCriticalSection(&g_cam_lock);
	}
	else if (pres == 2)
	{
		g_photo_st = CamSt::off;
		snprintf(g_photo_msg, sizeof(g_photo_msg), "Photo mode is off.");
		g_photo_msg_level = 0;
		if (ures > 0)
			wlog(lvl::info, "Photo mode: OFF (player unlocked%s%s, view back to the game camera).", (ures & CAM_UNDO_HUDS) ? ", HUD back" : "",
				(ures & CAM_UNDO_SUBS) ? ", subtitles back" : "");
		else
			wlog(lvl::info, "Photo mode: OFF (view back to the game camera; the unlock waits until the PlayerManager is there again).");
	}
	else if (ures > 0)
		wlog(lvl::info, "Photo mode: the add-on's key was removed from the game's lists (%s%s%s).", (ures & CAM_UNDO_UNLOCK) ? "player unlocked" : "",
			(ures & CAM_UNDO_HUDS) ? ", HUD back" : "", (ures & CAM_UNDO_SUBS) ? ", subtitles back" : "");
	if (ures == -1)
	{
		g_photo_st = CamSt::off;
		wlog(lvl::warn, "Photo mode: the undo (%s%s%s) could not be sent within 3 s: the PlayerManager was gone (a new level: the old lists went "
			"with it [inferred]).", (udrop & CAM_UNDO_UNLOCK) ? "unlock" : "", (udrop & CAM_UNDO_HUDS) ? " HUDs" : "", (udrop & CAM_UNDO_SUBS) ? " subtitles" : "");
	}
	if (fres == 1)
	{
		g_fp_st = CamSt::on;
		snprintf(g_fp_msg, sizeof(g_fp_msg), "First person is ON (%s).", fwhy);
		g_fp_msg_level = 0;
	}
	else if (fres == -1)
	{
		g_fp_st = CamSt::off;
		LeaveCriticalSection(&g_cam_lock);
		fp_refused(fwhy);
		EnterCriticalSection(&g_cam_lock);
	}
	else if (fres == 2)
	{
		g_fp_st = CamSt::off;
		snprintf(g_fp_msg, sizeof(g_fp_msg), "First person is off.");
		g_fp_msg_level = 0;
		wlog(lvl::info, "First person: OFF.");
	}
	static bool fp_on_logged = false;
	if (g_fp_st == CamSt::on && bone_tried && !fp_on_logged)
	{
		fp_on_logged = true;
		wlog(lvl::info, "First person: ON (%s, head bone %s, eye +%.2f up +%.2f forward, FOV %.0f, near %.2f).", fwhy, bone_ok ? "answered" : "not answered",
			c.fp_up, c.fp_fwd, c.fp_fov, c.fp_near);
		if (!bone_ok)
			wlog(lvl::warn, "First person: head bone not answered (SendByHash 0xDA5B4F17 = 0); using the root + 1.60 m.");
	}
	if (g_fp_st == CamSt::off)
		fp_on_logged = false;
	if (g_fp_st == CamSt::on && bone_tried)
	{
		if (handed && handed != g_fp_handed_logged)
		{
			wlog(lvl::info, "First person: the game has the camera (%s).", handed);
			g_fp_handed_logged = handed;
			g_fp_handed_was = true;
		}
		else if (!handed && g_fp_handed_was)
		{
			wlog(lvl::info, "First person: back.");
			g_fp_handed_was = false;
			g_fp_handed_logged = nullptr;
		}
	}
	// ---- input (overlay closed, game window in front)
	const bool input_ok = !g_overlay_open && game_is_foreground();
	const float dt = frame_dt();
	if (g_photo_st == CamSt::on && input_ok)
		photo_input(dt);
	if (g_fp_st == CamSt::on && input_ok)
		fp_input(dt);
	if (!input_ok)
	{
		g_pad_prev = 0xFFFF; // a pad button held while the overlay closes is not a press
		key_edge(VK_LBUTTON), key_edge(VK_RBUTTON); // 0.2.0-preview16: a click in the menu is not a gun click after it closes
		rawm::g_fresh = true; // build 13: mouse motion while the menu is open or the game is in the background is not a look
	}
	LeaveCriticalSection(&g_cam_lock);

	// photo mode set the freeze: it goes when photo mode goes (only if photo mode set it)
	if (g_photo_st == CamSt::off && g_photo_set_freeze)
	{
		g_photo_set_freeze = false;
		if (g_want.freeze_now)
			g_want.freeze_now = false;
	}

	// ---- 'present'-time writes
	if (h.shake_off || h.recoil_off || h.roll_off)
		effects_apply(s);
	if (h.cuts_off)
	{
		cuts_apply(s);
		if (g_cut_held && !g_cut_logged_on)
		{
			g_cut_logged_on = true;
			wlog(lvl::info, "Finisher camera: off (flag held on %d camera(s)).", g_cut_held);
		}
		if (g_cut_seen_active > g_cut_seen_logged)
		{
			g_cut_seen_logged = g_cut_seen_active;
			wlog(lvl::warn, "Finisher camera: a shot started anyway (%ld); please send logs.", (long)g_cut_seen_active);
		}
	}
	if (h.dist_on && g_dist_pending && GetTickCount64() >= g_dist_change_at && !s.loading && s.level_loaded)
	{
		g_dist_pending = false;
		const int n = dist_scan(s, h.dist_mul, false);
		g_dist_applied_mul = h.dist_mul;
		wlog(lvl::info, "Gameplay camera distance: x%.2f (%d database entries on %d camera(s)).", h.dist_mul, n, g_dist_cams);
	}

	// ---- probes
	probes_present(s);

	// ---- the hook runs while anything needs it (and one more frame to put the game's values back)
	EnterCriticalSection(&g_cam_lock);
	const bool need = c.photo_on || c.fp_on || c.photo_req || c.fp_req || c.undo || c.fov_on || c.p1_left > 0 || c.p2_left > 0 ||
		InterlockedCompareExchange(&g_ovr_n, 0, 0) > 0 || g_photo_st != CamSt::off || g_fp_st != CamSt::off;
	LeaveCriticalSection(&g_cam_lock);
	InterlockedExchange(&g_cam_live, (need && g_eng_hook) ? 1 : 0);
	if (need && !g_eng_hook && h.fov_on && g_cam_feat_ok)
	{
		char why[300];
		if (!cam_hook_ready(why, sizeof(why)) && !g_cam_hook_warned)
		{
			g_cam_hook_warned = true;
			wlog(lvl::warn, "Camera: %s; photo mode, first person and the field-of-view slider do nothing.", why);
		}
	}
}

// ---------------------------------------------------------------- hotkeys, "Switch everything off", reset, unload, report
// returns false when i is not a camera hotkey
bool cam_hk_fire(int i, char *what, size_t n, bool &toggled)
{
	switch (i)
	{
	case HK_PHOTO:
		InterlockedExchange(&g_cam_btn_photo, 1);
		toggled = false;
		snprintf(what, n, "Photo mode %s", g_photo_st == CamSt::off ? "start" : "stop");
		return true;
	case HK_FP:
		InterlockedExchange(&g_cam_btn_fp, 1);
		toggled = false;
		snprintf(what, n, "First person %s", g_fp_st == CamSt::off ? "on" : "off");
		return true;
	case HK_FOV:
		g_want.fov_on = !g_want.fov_on;
		snprintf(what, n, "Gameplay camera FOV %s (x%.2f)", g_want.fov_on ? "ON" : "OFF", g_want.fov_mul);
		return true;
	case HK_CUTS:
		g_want.cuts_off = !g_want.cuts_off;
		snprintf(what, n, "No finisher camera shots %s", g_want.cuts_off ? "ON" : "OFF");
		return true;
	case HK_SHAKE:
		g_want.shake_off = !g_want.shake_off;
		snprintf(what, n, "No camera shake %s", g_want.shake_off ? "ON" : "OFF");
		return true;
	default:
		return false;
	}
}

// "Switch everything off": photo mode / first person stop (their undo runs after the next update), every camera option off
void cam_undo_all(const Status &s)
{
	photo_request_stop(nullptr);
	fp_request_stop(nullptr);
	Settings &w = g_want, &h = g_have;
	if (h.roll_off)
		roll_restore(s);
	if (h.cuts_off)
		cuts_undo(s);
	if (h.dist_on)
		dist_scan(s, 1.0f, true);
	const bool any = h.fov_on || h.shake_off || h.recoil_off || h.roll_off || h.cuts_off || h.dist_on || w.photo_allow || w.fp_allow;
	w.fov_on = h.fov_on = w.fov_cuts = h.fov_cuts = false;
	w.shake_off = h.shake_off = w.recoil_off = h.recoil_off = w.roll_off = h.roll_off = false;
	w.cuts_off = h.cuts_off = false;
	w.dist_on = h.dist_on = false;
	w.photo_allow = h.photo_allow = w.fp_allow = h.fp_allow = false;
	g_dist_pending = false;
	probes_all_off("Switch everything off");
	if (any)
		wlog(lvl::info, "Camera: every camera option off (field of view, shake / recoil / roll, finisher shots, distance, photo mode and first "
			"person boxes); the game's values put back.");
}

void cam_reset()
{
	memset(&g_cs, 0, sizeof(g_cs));
	g_cs.fov_mul = 1.0f;
	InterlockedExchange(&g_cam_live, 0);
	InterlockedExchange(&g_ovr_n, 0);
	g_photo_st = g_fp_st = CamSt::off;
	g_cam_btn_photo = g_cam_btn_fp = 0;
	g_photo_set_freeze = false;
	g_photo_msg[0] = g_fp_msg[0] = g_cam_msg[0] = 0;
	g_cam_lsc = g_cam_clm = 0;
	g_cam_hook_warned = g_cam_fov_dirty = false;
	g_vis_n = 0;
	g_head_hidden = false;
	g_roll_n = 0;
	g_cut_held = 0;
	g_cut_logged_on = false;
	g_cut_cams[0] = g_cut_cams[1] = 0;
	g_dist_n = 0;
	g_dist_pending = false;
	g_p1_r = g_p1_w, g_p2_r = g_p2_w;
	for (int i = 0; i < P_COUNT; ++i)
		g_probe_want[i] = g_probe_run[i] = false;
	memset(g_key_prev, 0, sizeof(g_key_prev));
	g_pad_prev = 0;
}

// AddonUninit: the game may be shutting down, so no game object is touched (as the rest of the add-on): the hook goes with
// the slot restore; a player lock / HUD key of a photo session still on stays in the game's lists [inferred: until the level
// is unloaded]; probe files are closed
void cam_uninit()
{
	InterlockedExchange(&g_cam_live, 0);
	rawm::stop(); // build 13: the add-on's own DirectInput mouse
	if (g_photo_st != CamSt::off)
		wlog(lvl::warn, "Photo mode was on while the add-on unloads: the game objects are not touched now (they may be gone); the player lock / HUD "
			"key of the add-on stays in the game's lists until the level is unloaded [inferred].");
	for (int i = 0; i < P_COUNT; ++i)
		if (g_probe_run[i])
		{
			g_probe_run[i] = false;
			probe::close(g_probe_file[i]);
		}
}

// 0.2.0-preview7 (review finding MIN-9): this group's STATUS line (the per-frame step logs it after the core lines); returns the
// length as snprintf does (the caller checks it against kStatusLineMax)
int cam_status_line(char *b, size_t n)
{
	return snprintf(b, n, "STATUS cam photo=%d fp=%d fov=%d(x%.2f) shake=%d recoil=%d roll=%d cuts=%d dist=%d(x%.2f) live=%ld writes=%ld "
		"foreign=%ld", (int)(g_photo_st != CamSt::off), (int)(g_fp_st != CamSt::off), (int)g_have.fov_on, g_have.fov_mul, (int)g_have.shake_off,
		(int)g_have.recoil_off, (int)g_have.roll_off, (int)g_have.cuts_off, (int)g_have.dist_on, g_have.dist_mul, (long)g_cam_live, (long)g_cam_writes,
		(long)g_cam_foreign);
}
