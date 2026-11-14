// host_phys_fakes.inc - 0.2.0-preview6 physics group: a fake "PhysXCore.dll" for host.cpp (included at file scope, after
// setup_fake_code). NOT PhysX: a VirtualAlloc block registered with wm_test_px_module, whose NpActor / NpScene vtables sit at the
// 2.8.1.6 RVAs (0x28E9FC / 0x297324) and whose slots point to 5-byte jumps at the 2.8.1.6 method RVAs, which continue into the
// __thiscall stand-ins below. Each stand-in records what it was called with; the body methods count an "int3" when called on an
// actor without a body (the real 2.8.1.6 error path executes int3 there, research 1.3), which the add-on must never do.
#define FKTC __attribute__((thiscall))

struct FkActor
{
	uint32_t vt, ud;
	float pos[3], vel[3], ang[3];
	uint32_t bflags, aflags;
	float mass;
	int dyn, sleeping;
	uint32_t shapes[2], nshapes;
	int n_setpos, n_setvel, n_setang, n_force, n_wake, n_braise, n_bclear, n_araise, n_aclear;
	float force[3];
	uint32_t force_mode, force_wake;
	float wake_counter;
	float quat[4];          // 0.2.0-preview22: orientation (x, y, z, w); calloc leaves (0,0,0,0), fk_body sets identity
	int n_setquat;
};
struct FkScene
{
	uint32_t vt;
	int writable, nb;
	uint32_t pairs[32];
	uint32_t st_shape, dy_shape, dy_group;
	float st_dist, dy_dist;
	int nray;
	uint32_t ray_type[8], ray_groups[8];
	float ray_max[8];
	float wall_z0, wall_z1;
	int n_overlap, n_setpair;
	uint32_t ov_types, ov_groups;
	float ov_radius;
};
struct FkShape { uint32_t vt, ud, actor, group, mask[4]; };
static volatile int g_fk_int3 = 0;
static uintptr_t g_fkpx = 0, g_fk_type_rb = 0;

static void FKTC fa_setpos(FkActor *a, const float *p) { memcpy(a->pos, p, 12); ++a->n_setpos; }
static float *FKTC fa_getpos(FkActor *a, float *out) { memcpy(out, a->pos, 12); return out; }
static uint32_t FKTC fa_nbshapes(FkActor *a) { return a->nshapes; }
static uint32_t FKTC fa_shapes(FkActor *a) { return (uint32_t)(uintptr_t)a->shapes; }
static void FKTC fa_raiseA(FkActor *a, uint32_t f) { a->aflags |= f; ++a->n_araise; }
static void FKTC fa_clearA(FkActor *a, uint32_t f) { a->aflags &= ~f; ++a->n_aclear; }
static uint8_t FKTC fa_readA(FkActor *a, uint32_t f) { return (a->aflags & f) != 0; }
static uint8_t FKTC fa_isdyn(FkActor *a) { return a->dyn != 0; }
static float FKTC fa_mass(FkActor *a) { if (!a->dyn) { ++g_fk_int3; return 0.0f; } return a->mass; }
static void FKTC fa_setvel(FkActor *a, const float *v) { if (!a->dyn) { ++g_fk_int3; return; } memcpy(a->vel, v, 12); ++a->n_setvel; }
static void FKTC fa_setang(FkActor *a, const float *v) { if (!a->dyn) { ++g_fk_int3; return; } memcpy(a->ang, v, 12); ++a->n_setang; }
static float *FKTC fa_getvel(FkActor *a, float *out) { if (!a->dyn) ++g_fk_int3; memcpy(out, a->vel, 12); return out; }
static void FKTC fa_force(FkActor *a, const float *v, uint32_t mode, uint32_t wake)
{
	if (!a->dyn) { ++g_fk_int3; return; }
	memcpy(a->force, v, 12); a->force_mode = mode; a->force_wake = wake; ++a->n_force;
}
static uint8_t FKTC fa_sleeping(FkActor *a) { if (!a->dyn) ++g_fk_int3; return a->sleeping != 0; }
static void FKTC fa_wake(FkActor *a, float c) { if (!a->dyn) { ++g_fk_int3; return; } a->wake_counter = c; ++a->n_wake; }
static void FKTC fa_raiseB(FkActor *a, uint32_t f) { if (!a->dyn) { ++g_fk_int3; return; } a->bflags |= f; ++a->n_braise; }
static void FKTC fa_clearB(FkActor *a, uint32_t f) { if (!a->dyn) { ++g_fk_int3; return; } a->bflags &= ~f; ++a->n_bclear; }
static uint8_t FKTC fa_readB(FkActor *a, uint32_t f) { if (!a->dyn) ++g_fk_int3; return (a->bflags & f) != 0; }
static void FKTC fa_setquat(FkActor *a, const float *q) { memcpy(a->quat, q, 16); ++a->n_setquat; }
static float *FKTC fa_getquat(FkActor *a, float *out) { memcpy(out, a->quat, 16); return out; }

static void FKTC fs_setpair(FkScene *s, uint32_t, uint32_t, uint32_t) { ++s->n_setpair; }
static uint8_t FKTC fs_getpair(FkScene *s, uint32_t a, uint32_t b) { return (s->pairs[a & 31] >> (b & 31)) & 1; }
static uint32_t FKTC fs_nb(FkScene *s) { return (uint32_t)s->nb; }
static uint32_t FKTC fs_ray(FkScene *s, const float *ray, uint32_t type, uint8_t *hit, uint32_t groups, float maxd, uint32_t, const void *, void *)
{
	if (s->nray < 8)
		s->ray_type[s->nray] = type, s->ray_groups[s->nray] = groups, s->ray_max[s->nray] = maxd;
	++s->nray;
	uint32_t sh = 0;
	float d = 0.0f;
	if (type == 1 && s->st_shape && s->st_dist <= maxd)
		sh = s->st_shape, d = s->st_dist;
	if (type == 2 && s->dy_shape && s->dy_dist <= maxd && ((groups >> (s->dy_group & 31)) & 1))
		sh = s->dy_shape, d = s->dy_dist;
	if (!sh)
		return 0;
	memcpy(hit, &sh, 4);
	const float imp[3] = { ray[0] + ray[3] * d, ray[1] + ray[4] * d, ray[2] + ray[5] * d };
	memcpy(hit + 4, imp, 12);
	return sh;
}
static uint8_t FKTC fs_overlap(FkScene *s, const float *cap, uint32_t types, uint32_t groups, const void *)
{
	++s->n_overlap;
	s->ov_types = types, s->ov_groups = groups, s->ov_radius = cap[6];
	const float z = 0.5f * (cap[2] + cap[5]);
	return z >= s->wall_z0 && z <= s->wall_z1;
}
static uint8_t FKTC fs_writable(FkScene *s) { return (uint8_t)s->writable; }
static uint32_t FKTC fh_actor(FkShape *h) { return h->actor; }
static uint32_t FKTC fh_group(FkShape *h) { return h->group; }
static uint32_t *FKTC fh_mask(FkShape *h, uint32_t *out) { memcpy(out, h->mask, 16); return out; }

static void fk_jmp(uintptr_t at_addr, const void *fn)
{
	at<uint8_t>(at_addr) = 0xE9;
	at<int32_t>(at_addr + 1) = (int32_t)(reinterpret_cast<uintptr_t>(fn) - (at_addr + 5));
}
constexpr uint32_t kFkSize = 0x2A0000, kFkTextLo = 0x1000, kFkTextHi = 0x200000, kFkShapeVt = 0x290000, kFkShapeFn = 0x1F0000, kFkSpare = 0x1F0100;
// builds the fake module once: text filled with int3, the measured RVAs jump to the stand-ins, the two vtables at their RVAs
static bool fk_build()
{
	if (g_fkpx)
		return true;
	g_fkpx = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, kFkSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
	if (!g_fkpx)
		return false;
	memset(reinterpret_cast<void *>(g_fkpx + kFkTextLo), 0xCC, kFkTextHi - kFkTextLo);
	const void *afn[game::kPxActorRvaN] = { (void *)&fa_setpos, (void *)&fa_getpos, (void *)&fa_nbshapes, (void *)&fa_shapes, (void *)&fa_raiseA, (void *)&fa_clearA,
		(void *)&fa_readA, (void *)&fa_isdyn, (void *)&fa_mass, (void *)&fa_setvel, (void *)&fa_setang, (void *)&fa_getvel, (void *)&fa_force,
		(void *)&fa_sleeping, (void *)&fa_wake, (void *)&fa_raiseB, (void *)&fa_clearB, (void *)&fa_readB, (void *)&fa_setquat, (void *)&fa_getquat };
	static_assert(sizeof(afn) / sizeof(afn[0]) == game::kPxActorRvaN, "one stand-in per measured actor slot");
	for (int i = 0; i < game::kPxActorRvaN; ++i)
	{
		fk_jmp(g_fkpx + game::kPxActorRva[i].rva, afn[i]);
		at<uint32_t>(g_fkpx + game::kPx2816_NpActorVt + game::kPxActorRva[i].off) = (uint32_t)(g_fkpx + game::kPxActorRva[i].rva);
	}
	const void *sfn[6] = { (void *)&fs_setpair, (void *)&fs_getpair, (void *)&fs_nb, (void *)&fs_ray, (void *)&fs_overlap, (void *)&fs_writable };
	for (int i = 0; i < 6; ++i)
	{
		fk_jmp(g_fkpx + game::kPxSceneRva[i].rva, sfn[i]);
		at<uint32_t>(g_fkpx + game::kPx2816_NpSceneVt + game::kPxSceneRva[i].off) = (uint32_t)(g_fkpx + game::kPxSceneRva[i].rva);
	}
	fk_jmp(g_fkpx + kFkShapeFn, (void *)&fh_actor);
	fk_jmp(g_fkpx + kFkShapeFn + 0x10, (void *)&fh_group);
	fk_jmp(g_fkpx + kFkShapeFn + 0x20, (void *)&fh_mask);
	fk_jmp(g_fkpx + kFkSpare, (void *)&fa_setpos); // a setGlobalPosition at another address (the "unknown build" test)
	at<uint32_t>(g_fkpx + kFkShapeVt + 0x04) = (uint32_t)(g_fkpx + kFkShapeFn);
	at<uint32_t>(g_fkpx + kFkShapeVt + 0x0C) = (uint32_t)(g_fkpx + kFkShapeFn + 0x10);
	at<uint32_t>(g_fkpx + kFkShapeVt + 0x90) = (uint32_t)(g_fkpx + kFkShapeFn + 0x20);
	return true;
}
// a RigidBody (native, [rb+4] = the RigidBody type) with its fake NxActor and one shape
static FkActor *fk_body(uintptr_t &rb, float x, float y, float z, int move, int dyn, float mass, uint32_t group)
{
	FkActor *a = static_cast<FkActor *>(calloc(1, sizeof(FkActor)));
	FkShape *s = static_cast<FkShape *>(calloc(1, sizeof(FkShape)));
	rb = heap(0x100);
	at<uint32_t>(rb + 4) = (uint32_t)g_fk_type_rb;
	at<int32_t>(rb + 0x3C) = 1;
	at<int32_t>(rb + 0x40) = move;
	at<uint16_t>(rb + 0x48) = (uint16_t)group;
	at<float>(rb + 0xA0) = mass;
	at<uint32_t>(rb + 0xB4) = group == 1 ? 0x2042u : 0x1u;
	at<uint32_t>(rb + 0xC8) = (uint32_t)(uintptr_t)a;
	a->vt = (uint32_t)(g_fkpx + game::kPx2816_NpActorVt);
	a->ud = (uint32_t)rb;
	a->pos[0] = x, a->pos[1] = y, a->pos[2] = z;
	a->dyn = dyn, a->mass = mass;
	a->quat[3] = 1.0f;
	s->vt = (uint32_t)(g_fkpx + kFkShapeVt);
	s->ud = (uint32_t)rb;
	s->actor = (uint32_t)(uintptr_t)a;
	s->group = group;
	s->mask[0] = at<uint32_t>(rb + 0xB4), s->mask[1] = 1u << 1, s->mask[3] = group == 1 ? 0x4u : 0x8u;
	a->shapes[0] = (uint32_t)(uintptr_t)s;
	a->nshapes = 1;
	return a;
}
static FkShape *fk_shape_of(FkActor *a) { return reinterpret_cast<FkShape *>((uintptr_t)a->shapes[0]); }
// an ArticulatedBody whose body list is inline at +0x3C (storage) / +0x40 (count), hung on a node's +0x154 handle
static uintptr_t fk_attach(uintptr_t node, const std::vector<uintptr_t> &rbs)
{
	const uintptr_t ab = heap(0x80), L = make_list(rbs), h = heap(8);
	at<uint32_t>(ab + 0x3C) = at<uint32_t>(L);
	at<uint32_t>(ab + 0x40) = at<uint32_t>(L + 4);
	at<uint32_t>(h) = (uint32_t)ab;
	at<uint32_t>(node + 0x154) = (uint32_t)h;
	return ab;
}
static float fk_cy(const std::vector<FkActor *> &v, int k)
{
	float s = 0;
	for (FkActor *a : v) s += a->pos[k];
	return v.empty() ? 0.0f : s / (float)v.size();
}
