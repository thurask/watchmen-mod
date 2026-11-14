// host_phys.inc - 0.2.0-preview6 physics group: the self-test block (included inside selftest() in host.cpp, after the overlays
// group's block). Fake game objects at the real addresses plus the fake PhysXCore of host_phys_fakes.inc; NOT the game, NOT PhysX.
printf("== 0.2.0-preview6 physics group: patches, PhysX layer, probes, bring enemies, bodies, kick, gun, noclip / fly\n");
{
	auto px_module = (void (*)(uint32_t, uint32_t, uint32_t, uint32_t))GetProcAddress(addon, "wm_test_px_module");
	CHECK(px_module != nullptr, "physics test control found (wm_test_px_module)");
	CHECK(log_text().find(", ragdoll patches ok, area patch ok") != std::string::npos, "start-up check: the StateDead and command_character_deactivate signatures match");
	open_overlay(nullptr, false, 0);
	set_fg(1);
	for (int vk = 0; vk < 256; ++vk) set_key(vk, 0);
	// a running level: game mode 1, scene 9 (checkpoint 930), not loading, the player Rorschach at (15, 0, 0)
	at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 0; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc;
	at<int32_t>(mem(gsc) + 0x24) = 930;
	at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({}); at<int32_t>(mem(pctrl) + 0x24) = 0;
	const uint32_t keep_play = at<uint32_t>(mem(charlib) + 0x14), keep_act = at<uint32_t>(mem(charlib) + 0x18), keep_lod = at<uint32_t>(mem(charlib) + 0x20);
	const uint32_t keep_vis = at<uint32_t>(mem(ror) + 0x24), keep_physr_m = at<uint32_t>(phys_r + 0x10), keep_M = at<uint32_t>(0x00E165AC);
	const uint32_t keep_ps30 = at<uint32_t>(ps + 0x30);
	const float keep_gdt = at<float>(0x00E14308);
	at<uint32_t>(mem(charlib) + 0x14) = (uint32_t)make_list({ ror, nite });
	hp(ror) = 60.0f; hp(nite) = 90.0f;
	at<uint32_t>(phys_r + 0x10) = (uint32_t)heap(0x400); // CharacterPhysics members with room for +0x198 / +0xF0
	at<int32_t>(mem(phys_r) + 4) = 0;
	fk_grapple_phys = 0;
	at<uint32_t>(game::kWorldLib) = (uint32_t)worldlib; at<float>(killnode + 0x8C) = -50.0f; gtime = 200.0f;
	at<float>(0x00E14308) = 0.05f;
	set_pos(ror, 0.0f, 0.0f, 0.0f);
	at<uint32_t>(mem(ror) + 0x24) = 0;
	fk_sbh_profile = nullptr;

	printf("  -- code patches (experimental boxes): StateDead PR1-3 and command_character_deactivate DA\n");
	{
		static const uint8_t n2[2] = { 0x90, 0x90 }, n6[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 }, da[6] = { 0xE9, 0x83, 0x00, 0x00, 0x00, 0x90 };
		log_mark();
		tick("Keep dead bodies as ragdolls (experimental)");
		CHECK(code_is(0x006BB814, n2, 2) && code_is(0x006BB81B, n2, 2) && code_is(0x006BB843, n6, 6) && log_has("Ragdolls: kept as physics (StateDead patched at 0x6BB814, 0x6BB81B, 0x6BB843)."),
			"ragdolls box: 0x6BB814 jnp, 0x6BB81B jne -> 90 90, 0x6BB843 fsub -> 6 x 90 (logged)");
		CHECK(at<uint8_t>(game::kSweepTarget) == 0xE9 && at<uint8_t>(game::kSweepTarget + 5) == 0x90 && code_is(game::kSweepTarget + 6, game::kSigSweepTarget.bytes + 6, 10) &&
			prot_of(game::kSweepTarget) == PAGE_EXECUTE_READ && log_has("Ragdolls: sweep guard installed: CharacterRootLogic.command_sweep_target_detected 0x6879ED -> 0x"),
			"build 17: with the ragdolls box, the sweep guard at 0x6879ED (E9 + 90, the other 10 signature bytes untouched; logged)");
		CHECK(code_is(0x006BB806, game::kSigDeadRest.bytes, 14) && code_is(0x006BB816, game::kSigDeadLod.bytes + 4, 5) && code_is(0x006BB83D, game::kSigDeadUber.bytes, 6) &&
			code_is(0x006BB849, game::kSigDeadUber.bytes + 12, 4) && prot_of(0x006BB814) == PAGE_EXECUTE_READ, "every other signature byte untouched; page back to PAGE_EXECUTE_READ");
		untick("Keep dead bodies as ragdolls (experimental)");
		CHECK(code_is(0x006BB806, game::kSigDeadRest.bytes, 16) && code_is(0x006BB812, game::kSigDeadLod.bytes, 16) && code_is(0x006BB83D, game::kSigDeadUber.bytes, 16) &&
			log_has("Ragdolls: StateDead restored (3 of 3 sites)") && at<uint8_t>(game::kSweepTarget) == 0xE9,
			"box off: the three sites hold the game's bytes again (logged); the sweep guard stays (bodies kept so far are still in the world)");
		// build 17: the guard lets a sweep target through only when the chain the handler reads is there
		{
			const uint32_t keep10 = at<uint32_t>(task5 + 0x10);
			const uintptr_t tm = heap(0x20);
			at<uint32_t>(task5 + 0x10) = (uint32_t)tm; // the handler's own first reads: [[ctx +0x10] +4]
			const uintptr_t good = make_entity(cls_other, 0x200), torn = make_entity(cls_other, 0x200);
			const uintptr_t o1 = heap(0x40), o2 = heap(0x40), o3 = heap(0x40), o4 = heap(0xA0);
			at<uint32_t>(mem(good) + game::kCR_SweepCtrl) = (uint32_t)o1; at<uint32_t>(o1 + 0x10) = (uint32_t)o2; at<uint32_t>(o2 + 0x1C) = (uint32_t)o3;
			at<uint32_t>(o3 + 0x10) = (uint32_t)o4;
			at<uint32_t>(mem(torn) + game::kCR_SweepCtrl) = 0;
			uint32_t ag[4] = { (uint32_t)good, 0, 0, 0 }, at_[4] = { (uint32_t)torn, 0, 0, 0 };
			bool b1 = false, b2 = false;
			const int s0 = fk_sweep_body;
			call_h(game::kSweepTarget, ror, ag, &b1);
			const bool ran = fk_sweep_body == s0 + 1;
			call_h(game::kSweepTarget, ror, at_, &b2);
			CHECK(ran && fk_sweep_body == s0 + 1 && b1 && b2, "build 17: a target with the whole chain runs the game's handler; one with members +0x144 = 0 (torn down) is skipped; stack balanced");
			at<uint32_t>(task5 + 0x10) = keep10;
		}
		tick("Keep dead bodies when the game tidies up an area (experimental)");
		CHECK(code_is(0x0068F295, da, 6) && code_is(0x0068F291, game::kSigCharDeactivate.bytes, 4) && code_is(0x0068F29B, game::kSigCharDeactivate.bytes + 10, 6) &&
			log_has("Bodies: kept when areas are switched off (0x68F295 patched)."), "areas box: 'je 0x68F31D' -> 'jmp 0x68F31D' + nop (logged)");
		untick("Keep dead bodies when the game tidies up an area (experimental)");
		CHECK(code_is(0x0068F291, game::kSigCharDeactivate.bytes, 16) && log_has("Bodies: the game tidies up areas again (0x68F295)."), "box off: restored");
	}

	// ---- the fake PhysX world: module, scene 0, the RigidBody type, the hero's capsule, corpses, enemies, LOD control, event lib
	CHECK(fk_build(), "fake PhysXCore block built (vtables at the 2.8.1.6 RVAs)");
	g_fk_type_rb = heap(0x80);
	at<uint32_t>(0x00E15218) = (uint32_t)g_fk_type_rb; at<uint32_t>(0x00E151D8) = (uint32_t)heap(0x80);
	px_module((uint32_t)g_fkpx, kFkSize, (uint32_t)(g_fkpx + kFkTextLo), (uint32_t)(g_fkpx + kFkTextHi));
	FkScene *sc = static_cast<FkScene *>(calloc(1, sizeof(FkScene)));
	sc->vt = (uint32_t)(g_fkpx + game::kPx2816_NpSceneVt); sc->writable = 1; sc->nb = 77; sc->wall_z0 = 1000.0f; sc->wall_z1 = 1001.0f;
	sc->pairs[1] = (1u << 1) | (1u << 5); sc->pairs[10] = (1u << 0) | (1u << 5) | (1u << 10);
	at<uint32_t>(ps + 0x30) = (uint32_t)(uintptr_t)sc; at<uint8_t>(ps + 0xB0) = 0; at<uint8_t>(ps + 0xB1) = 0;
	uintptr_t rb_cap = 0;
	FkActor *cap = fk_body(rb_cap, 0.0f, 0.9f, 0.0f, 2, 1, 50.0f, 1);
	fk_attach(phys_r, { rb_cap });
	// camera block: C = M+0x60, view V = M+0x180 (identity: forward +z)
	const uintptr_t pM = heap(0x300);
	for (int k = 0; k < 4; ++k) at<float>(pM + 0x180 + 20 * k) = 1.0f;
	at<float>(pM + 0x60) = 15.0f; at<float>(pM + 0x64) = 1.7f; at<float>(pM + 0x68) = -3.0f;
	at<float>(pM + 0x70) = 0.0f; at<float>(pM + 0x74) = 0.0f; at<float>(pM + 0x78) = 1.0f;
	at<uint32_t>(0x00E165AC) = (uint32_t)pM;
	auto mk_phys = [&](uintptr_t e, int32_t state) { const uintptr_t p = make_entity(cls_other, 0x400); at<int32_t>(mem(p) + 4) = state; at<uint32_t>(mem(e) + 0x28) = (uint32_t)p; return p; };
	// living enemies: A, B fighting far away, C fighting but 1 m away, D a boss, E not fighting, F in a ragdoll
	const uintptr_t eA = mk_enemy(33, 100.0f), eB = mk_enemy(33, 100.0f), eC = mk_enemy(33, 100.0f), eD = mk_enemy(35, 900.0f), eE = mk_enemy(33, 100.0f), eF = mk_enemy(33, 100.0f);
	for (uintptr_t e : { eA, eB, eC, eD, eE, eF }) { mind(e) = 1; mk_phys(e, 0); }
	mind(eE) = 0; at<int32_t>(mem(at<uint32_t>(mem(eF) + 0x28)) + 4) = 2;
	set_pos(eA, 40, 0, 0); set_pos(eB, 45, 0, 0); set_pos(eC, 16, 0, 0); set_pos(eD, 60, 0, 0); set_pos(eE, 50, 0, 0); set_pos(eF, 55, 0, 0);
	// corpses: K1 (3 ragdoll bodies), K2 (2), K3 frozen (visual without an articulated body), K4 (a body without PhysX body: isDynamic 0)
	const uintptr_t k1 = mk_enemy(33, 0.0f), k2 = mk_enemy(33, 0.0f), k3 = mk_enemy(33, 0.0f), k4 = mk_enemy(33, 0.0f);
	std::vector<FkActor *> b1, b2;
	std::vector<uintptr_t> r1, r2;
	for (int i = 0; i < 3; ++i) { uintptr_t r; b1.push_back(fk_body(r, 30.0f + 0.5f * i, 0.2f * i, 0.0f, 2, 1, 10.0f, 10)); r1.push_back(r); }
	for (int i = 0; i < 2; ++i) { uintptr_t r; b2.push_back(fk_body(r, 35.0f, 0.0f, 1.0f * i, 2, 1, 30.0f, 10)); r2.push_back(r); }
	uintptr_t r4 = 0;
	FkActor *b4 = fk_body(r4, 38.0f, 0.0f, 0.0f, 2, 0, 10.0f, 10);
	std::vector<uintptr_t> vis;
	for (uintptr_t k : { k1, k2, k3, k4 }) { const uintptr_t v = make_entity(cls_other, 0x200); at<uint32_t>(mem(k) + 0x24) = (uint32_t)v; vis.push_back(v); mk_phys(k, 2); }
	fk_attach(vis[0], r1); fk_attach(vis[1], r2); fk_attach(vis[3], { r4 });
	at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA, eB, eC, eD, eE, eF, k1, k2, k3, k4 });
	const uintptr_t lodc = make_entity(cls_other, 0x40);
	at<uint32_t>(mem(lodc) + 0x1C) = (uint32_t)make_list({ k1, eA });
	at<uint32_t>(mem(charlib) + 0x20) = (uint32_t)lodc;
	const uintptr_t gel = make_entity(cls_other, 0x40), gec = make_entity(cls_other, 0x40);
	at<uint32_t>(mem(gel) + 0) = (uint32_t)gec; at<uint32_t>(0x00E171A8) = (uint32_t)gel;
	// the static and dynamic shapes the fake raycast reports
	FkShape *wall = static_cast<FkShape *>(calloc(1, sizeof(FkShape)));
	wall->vt = (uint32_t)(g_fkpx + kFkShapeVt);
	sc->st_shape = (uint32_t)(uintptr_t)wall; sc->st_dist = 20.0f;
	sc->dy_shape = b2[0]->shapes[0]; sc->dy_group = 10; sc->dy_dist = 4.0f;
	auto writes_of = [&](FkActor *a) { return a->n_setpos + a->n_setvel + a->n_setang + a->n_force + a->n_wake + a->n_braise + a->n_bclear + a->n_araise + a->n_aclear; };
	auto all_writes = [&]() { int n = writes_of(cap) + writes_of(b4) + sc->n_setpair; for (FkActor *a : b1) n += writes_of(a); for (FkActor *a : b2) n += writes_of(a); return n; };
	auto count_of = [](const std::string &t, const char *s) { int n = 0; for (size_t p = t.find(s); p != std::string::npos; p = t.find(s, p + 1)) ++n; return n; };
	auto hupd = [&](int n) { for (int i = 0; i < n; ++i) { update(); frame(1); } };
	frame(2);

	printf("  -- read-only probes (P1 phys_layer, P3 phys_capsule, P4 phys_collision, P2 phys_corpses)\n");
	{
		set_pos(ror, 15.0f, 0.0f, 0.0f); cap->pos[0] = 15.0f; cap->vel[0] = 3.0f;
		log_mark();
		const int w0 = all_writes();
		tick("phys_layer: PhysX build, write window, hero capsule, group matrix, crosshair rays (10 samples; aim at a prop or a body)##pgprobe0");
		CHECK(log_has("PhysX: PhysXCore self-test at 0x") && log_has("(the known 2.8.1.6 layout), code 0x") && log_has("0 of 26 vtable slots differ"),
			"PhysX module: the self-test block, every vtable slot at its 2.8.1.6 RVA: the known build (logged)");
		hupd(60);
		std::string pf = newest_probe("phys_layer");
		CHECK(count_of(pf, "sample f=") == 10 && pf.find("known 2.8.1.6 layout: yes (0 of 26 slots differ)") != std::string::npos && count_of(pf, ": ok (0x") == 26 &&
			pf.find("DIFF") == std::string::npos, "phys_layer: 10 samples, header with the 24 RVAs all ok");
		CHECK(pf.find("class RigidBody phys_type 1 move_type 2 group 1 rb_mass 50.0000 sheet 0x2042") != std::string::npos &&
			pf.find("userData_ok 1 vtable_ok 1 isDynamic 1 getMass 50.0000") != std::string::npos, "phys_layer: the hero's capsule = RigidBody, dynamic, mass 50, group 1");
		CHECK(pf.find("post-update: pend0=0 pend1=0 isWritable=1 nbActors=77") != std::string::npos && pf.find("getActor_ok 1 group 1 groupsMask 00002042 00000002 00000000 00000004") != std::string::npos,
			"phys_layer: write window from the hook, shape group and the 4 mask words");
		CHECK(pf.find("F(from V) 0.0000 0.0000 1.0000 (ok 1) dot(F, M+0x70 normalised) 1.0000") != std::string::npos &&
			pf.find("static dist 20.0000") != std::string::npos && pf.find("dynamic (all groups) dist 4.0000 group 10 class RigidBody move_type 2 mass 30.0000") != std::string::npos,
			"phys_layer: camera forward from V vs M+0x70, the crosshair's static and dynamic hits");
		CHECK(count_of(pf, "group collision matrix") == 1 && pf.find("     1: 00000022") != std::string::npos && pf.find("    10: 00000421") != std::string::npos,
			"phys_layer: the 32 x 32 group matrix once (row 1 = groups 1 and 5, row 10 = 0, 5, 10)");
		CHECK(log_has("Probe phys_layer: finished, "), "phys_layer: finished by itself");
		tick("phys_capsule: the hero's capsule body for 120 frames (walk and fall)##pgprobe2");
		hupd(122);
		pf = newest_probe("phys_capsule");
		CHECK(count_of(pf, "phys_state=0 edccother=0 capsule=2") == 120 && pf.find("actor 15.0000 0.9000 0.0000 vel 3.0000 0.0000 0.0000 body_flags 0x000") != std::string::npos &&
			log_has("Probe phys_capsule: finished, 120 lines"), "phys_capsule: 120 frames of the capsule (position, velocity, flags), then finished");
		tick("phys_collision: collision masks of the hero's capsule and of dead bodies (one snapshot, next to a body)##pgprobe3");
		hupd(2);
		pf = newest_probe("phys_collision");
		CHECK(pf.find("hero capsule shape: group 1 groupsMask 00002042 00000002 00000000 00000004") != std::string::npos && pf.find("pair (1, 10): 0") != std::string::npos &&
			pf.find("pair (1, 5): 1") != std::string::npos && pf.find("pair (10, 10): 1") != std::string::npos && count_of(pf, "corpse 0x") == 6 &&
			log_has("Probe phys_collision: no shared mask word: real contact also needs 0x2 ORed into word 0"), "phys_collision: masks, pairs and the decision rule of research 6.3");
		at<uint8_t>(ps + 0xB0) = 1; // scene 0 simulating: the probe does not call PhysX
		const int ov0 = sc->nray;
		tick("phys_collision: collision masks of the hero's capsule and of dead bodies (one snapshot, next to a body)##pgprobe3");
		hupd(2);
		pf = newest_probe("phys_collision");
		CHECK(pf.find("the physics scene was not idle (try again)") != std::string::npos && sc->nray == ov0, "phys_collision while scene 0 simulates: no PhysX call, says so");
		at<uint8_t>(ps + 0xB0) = 0;
		tick("phys_corpses: every dead body once a second (10 min at most; play a big fight)##pgprobe1");
		frame(1); update(); frame(1);
		untick("phys_corpses: every dead body once a second (10 min at most; play a big fight)##pgprobe1");
		pf = newest_probe("phys_corpses");
		CHECK(pf.find("corpses=4 active=12 lod=2 nbActors=77") != std::string::npos && pf.find("placeholder=0 active=1 lod=1 phys_state=2 capsule=0") != std::string::npos &&
			pf.find("bodies=3 awake=3") != std::string::npos && pf.find("pagefile=") != std::string::npos, "phys_corpses: totals, per corpse LOD / bodies / awake bodies, memory");
		CHECK(all_writes() == w0 && g_fk_int3 == 0, "probes: no PhysX write, no body method on a body-less actor (%d writes)", all_writes() - w0);
	}

	printf("  -- bring enemies to me (build_now): stand trail, candidates, spots, the game's teleport\n");
	{
		Sleep(3100); // no add-on move in the last 3 s (the trail is not sampled right after one)
		log_mark();
		draw("Bring enemies to me", "", true); frame(1);
		CHECK(log_has("Bring enemies: refused (no standing spots known yet"), "no standing spots yet: refused (logged)");
		for (int i = 0; i <= 60; ++i) { set_pos(ror, 0.25f * i, 0.0f, 0.0f); gframe(1, 0.05f); }
		draw("", "", true);
		const std::string line = drew_line("Standing spots known:");
		const int spots = atoi(line.c_str() + line.find(':') + 1);
		CHECK(spots >= 8 && spots <= 11, "walking 15 m on flat ground: %d standing spots (1.5 m apart)", spots);
		sbh_calls.clear();
		log_mark();
		draw("Bring enemies to me", "", true); frame(1);
		CHECK(tp_to(eA) == nullptr, "pressed: nothing sent from 'present'");
		update(); frame(1);
		const SbhCall *ta = tp_to(eA), *tb = tp_to(eB);
		CHECK(ta && tb && !tp_to(eC) && !tp_to(eD) && !tp_to(eE) && !tp_to(eF), "after the update: A and B teleported; near, boss, not fighting and ragdoll left alone");
		if (ta && tb)
		{
			const float h0[3] = { 15, 0, 0 };
			const float da = phys::dist3(ta->a, h0), db = phys::dist3(tb->a, h0), dab = phys::dist3(ta->a, tb->a);
			CHECK(approx(ta->a[1], 0.05f) && approx(tb->a[1], 0.05f) && approx(ta->a[2], 0.0f) && ta->a[0] >= 0.0f && ta->a[0] <= 15.0f && da >= 1.5f && db >= 1.5f &&
				dab >= 1.5f && da <= db, "spots: on the walked line, y + 0.05, 1.5 m from the hero and from each other, the nearest enemy gets the nearest spot (%.2f / %.2f m)", da, db);
			CHECK(approx(ta->a[3], fk_q[0]) && approx(ta->a[4], fk_q[1]) && approx(ta->a[5], fk_q[2]) && approx(ta->a[6], fk_q[3]), "each keeps its own orientation (GetWorldOrient)");
		}
		CHECK(log_has("Bring enemies: 2 brought, 3 skipped (1 busy, 1 bosses, 1 not fighting yet, 0 no free spot).") && log_has("  brought enemy 0x"),
			"result logged: 2 brought, 3 skipped (busy, boss, not fighting), each move listed");
		untick("Only enemies already fighting");
		set_slider("Max enemies##bring", 1.0f); draw("", "", true);
		sbh_calls.clear();
		draw("Bring enemies to me", "", true); frame(1); update(); frame(1);
		int n = 0;
		for (const SbhCall &c : sbh_calls) n += c.hash == game::kHashTeleport;
		CHECK(n == 1 && tp_to(eA), "max 1, also enemies not fighting yet: only the nearest (A) brought");
		tick("Only enemies already fighting"); set_slider("Max enemies##bring", 12.0f); draw("", "", true);
	}
	// the corpses / kick / gun / fly tests below keep the trail and the hero at (15, 0, 0)

	printf("  -- bring / stack dead bodies (experimental)\n");
	{
		const SbhCall *ta = nullptr;
		sbh_calls.clear();
		draw("Bring enemies to me", "", true); frame(1); update(); frame(1); // the spot list A / B get, for comparison
		ta = tp_to(eA);
		const SbhCall *tb = tp_to(eB);
		log_mark();
		draw("Bring bodies to me", "", true); frame(1);
		CHECK(drew("(Bring bodies to me) (disabled)") && drew("(Stack bodies here) (disabled)") && !log_has("Bodies: "), "without the allow box: the two buttons are greyed out, nothing happens");
		tick("Allow moving dead bodies (experimental)");
		const float d01[3] = { b1[1]->pos[0] - b1[0]->pos[0], b1[1]->pos[1] - b1[0]->pos[1], b1[1]->pos[2] - b1[0]->pos[2] };
		g_cam_calls.clear();
		draw("Bring bodies to me", "", true); frame(1); update(); frame(1);
		CHECK(log_has("Bodies: 2 moved (brought, 5 bodies), 1 frozen skipped (no physics left), 1 invalid, 0 without a free spot."), "2 corpses moved, the frozen and the body-less one counted");
		{
			// build 14: each moved corpse's own node follows (Transform::SetWorldPos); these nodes were far from their bodies (at 0, 0, 0), so each is put under
			// its body; the visual (a separate node that did not follow in this fake) gets the same move
			const CamCall *n1 = nullptr, *v1 = nullptr;
			for (const CamCall &c : g_cam_calls) { if (c.fn == 0 && c.self == (uint32_t)k1) n1 = &c; if (c.fn == 0 && c.self == (uint32_t)vis[0]) v1 = &c; }
			CHECK(n1 && approx(n1->a[0], fk_cy(b1, 0)) && approx(n1->a[1], fk_cy(b1, 1) - 0.2f) && approx(n1->a[2], fk_cy(b1, 2)) && v1 && approx(v1->a[0], n1->a[0]) &&
				log_has("Their own nodes moved too: 2 (0 back to their place against the body when it went limp, 2 put under the body, 2 visual(s) separately, 0 hanging under their root)."),
				"build 14: the corpse's node moved under its moved body (centroid - 0.2 m), its visual node the same way; logged");
		}
		CHECK(ta && tb && approx(fk_cy(b1, 0), ta->a[0]) && approx(fk_cy(b1, 1), 0.4f) && approx(fk_cy(b1, 2), ta->a[2]) && approx(fk_cy(b2, 0), tb->a[0]) && approx(fk_cy(b2, 1), 0.4f),
			"each corpse's centroid lands on its own spot + 0.4 m (the spots enemies A / B got)");
		CHECK(approx(b1[1]->pos[0] - b1[0]->pos[0], d01[0]) && approx(b1[1]->pos[1] - b1[0]->pos[1], d01[1]) && approx(b1[1]->pos[2] - b1[0]->pos[2], d01[2]),
			"every body of a corpse moved by the same offset (the joints stay as they were)");
		CHECK(b1[0]->n_setpos == 1 && b1[0]->n_setvel == 1 && b1[0]->n_setang == 1 && b1[0]->n_wake == 1 && approx(b1[0]->wake_counter, 0.4f) && approx(b1[0]->vel[0], 0.0f) &&
			b4->n_setpos == 0 && g_fk_int3 == 0, "per body: setGlobalPosition, velocities 0, wakeUp(0.4); the body without a PhysX body never touched");
		{
			// 0.2.0-preview15 (review MINOR-9): a visual whose parent chain (transform +0x40) reaches its root follows the root and is not moved
			// again: k1's visual directly under k1, k2's under a node under k2
			const uintptr_t mid = make_entity(cls_other, 0x200);
			at<uint32_t>(vis[0] + game::kNode_ParentTr) = (uint32_t)(k1 + game::kNode_World);
			at<uint32_t>(vis[1] + game::kNode_ParentTr) = (uint32_t)(mid + game::kNode_World);
			at<uint32_t>(mid + game::kNode_ParentTr) = (uint32_t)(k2 + game::kNode_World);
			g_cam_calls.clear();
			log_mark();
			draw("Bring bodies to me", "", true); frame(1); update(); frame(1);
			int vmoves = 0, nmoves = 0;
			for (const CamCall &c : g_cam_calls)
				vmoves += c.fn == 0 && (c.self == (uint32_t)vis[0] || c.self == (uint32_t)vis[1]), nmoves += c.fn == 0 && (c.self == (uint32_t)k1 || c.self == (uint32_t)k2);
			CHECK(nmoves == 2 && vmoves == 0 && log_has(" 0 visual(s) separately, 2 hanging under their root)."),
				"build 15: both roots moved, their visuals (child, grandchild) not moved separately; logged");
			at<uint32_t>(vis[0] + game::kNode_ParentTr) = 0; at<uint32_t>(vis[1] + game::kNode_ParentTr) = 0;
		}
		draw("Stack bodies here", "", true); frame(1); update(); frame(1);
		const float c1[3] = { fk_cy(b1, 0), fk_cy(b1, 1), fk_cy(b1, 2) }, c2[3] = { fk_cy(b2, 0), fk_cy(b2, 1), fk_cy(b2, 2) }, h0[3] = { 15, 0, 0 };
		CHECK(approx(c1[1], 0.5f) && approx(c2[1], 0.95f) && fabsf(c1[0] - c2[0]) <= 0.3f && fabsf(c1[2] - c2[2]) <= 0.3f && phys::distxz(c1, h0) >= 1.0f && phys::distxz(c1, h0) <= 4.0f &&
			log_has("Bodies: 2 moved (stacked, 5 bodies)") && log_has(" Stack: 1 column(s), up to 24 bodies high (ceiling 20.3 m above the spot)."),
			"stacked: 0.5 m and 0.95 m above one spot about 2.5 m from the hero (jitter within 0.15 m); preview27: the fake's static shape 20 m along any ray: a high ceiling, one column (logged)");
		{
			// 0.2.0-preview27: a ceiling 1.3 m above the spot (the static ray up from 0.3 m hits 1.0 m on): one body per column
			const uint32_t keep_sh = sc->st_shape; const float keep_d = sc->st_dist;
			sc->st_shape = 0x1234; sc->st_dist = 1.0f;
			log_mark();
			draw("Stack bodies here", "", true); frame(1); update(); frame(1);
			sc->st_shape = keep_sh; sc->st_dist = keep_d;
			const float d1[3] = { fk_cy(b1, 0), fk_cy(b1, 1), fk_cy(b1, 2) }, d2[3] = { fk_cy(b2, 0), fk_cy(b2, 1), fk_cy(b2, 2) };
			const float dxz = phys::distxz(d1, d2);
			CHECK(approx(d1[1], 0.5f) && approx(d2[1], 0.5f) && dxz >= 0.6f && dxz <= 1.45f && log_has(" Stack: 2 column(s), up to 1 bodies high (ceiling 1.3 m above the spot)."),
				"preview27: ceiling 1.3 m up: each column takes 1 body, the second 1 m out at the bottom (%.2f m apart; logged)", dxz);
		}
		at<uint8_t>(ps + 0xB0) = 1; // scene 0 simulating
		draw("Bring bodies to me", "", true); frame(1); update(); frame(1);
		CHECK(log_has("Bodies: refused (the physics scene is not writable right now (try again))."), "scene 0 not idle ([ps+0xB0] = 1): nothing written");
		at<uint8_t>(ps + 0xB0) = 0; sc->writable = 0;
		draw("Bring bodies to me", "", true); frame(1); update(); frame(1);
		CHECK(log_has("Bodies: refused (the physics scene is not writable right now"), "NxScene::isWritable 0: nothing written");
		sc->writable = 1;
		// another PhysX build: one actor slot elsewhere in the module
		at<uint32_t>(g_fkpx + game::kPx2816_NpActorVt + 0x18) = (uint32_t)(g_fkpx + kFkSpare);
		px_module((uint32_t)g_fkpx, kFkSize, (uint32_t)(g_fkpx + kFkTextLo), (uint32_t)(g_fkpx + kFkTextHi));
		log_mark();
		frame(1);
		draw("Bring bodies to me", "", true); frame(1);
		CHECK(log_has("UNKNOWN layout: reads only, writes need the experimental box") && log_has("1 of 26 vtable slots differ") &&
			log_has("Bodies (bring): refused (the PhysX build is unknown (see the unknown-build box))."), "unknown PhysX build: logged, writes refused");
		draw("", "", true);
		CHECK(drew("[ ] Allow physics writes on an unknown PhysX build (experimental)"), "the unknown-build box appears (off)");
		tick("Allow physics writes on an unknown PhysX build (experimental)");
		const int sp0 = b1[0]->n_setpos;
		draw("Bring bodies to me", "", true); frame(1); update(); frame(1);
		CHECK(b1[0]->n_setpos == sp0 + 1 && log_has("PhysX: writes on an unknown PhysX build ALLOWED (experimental box)."), "box ticked: the moves go through the other build's vtable");
		untick("Allow physics writes on an unknown PhysX build (experimental)");
		at<uint32_t>(g_fkpx + game::kPx2816_NpActorVt + 0x18) = (uint32_t)(g_fkpx + 0x128DA0);
		px_module((uint32_t)g_fkpx, kFkSize, (uint32_t)(g_fkpx + kFkTextLo), (uint32_t)(g_fkpx + kFkTextHi));
		frame(1);
	}

	printf("  -- kick dead bodies (experimental)\n");
	{
		set_pos(ror, 15.0f, 0.0f, 0.0f);
		cap->pos[0] = 15.0f; cap->pos[1] = 0.9f; cap->pos[2] = 0.0f; cap->vel[0] = 3.0f;
		b1[0]->pos[0] = 15.3f; b1[0]->pos[1] = 1.1f; b1[0]->pos[2] = 0.0f;
		b1[1]->pos[0] = 15.0f; b1[1]->pos[1] = 1.0f; b1[1]->pos[2] = 5.0f;
		b1[2]->pos[0] = 15.0f; b1[2]->pos[1] = 1.0f; b1[2]->pos[2] = 6.0f;
		for (FkActor *a : b2) a->pos[2] = 20.0f;
		log_mark();
		tick("Kick dead bodies when you walk into them (experimental)");
		update(); frame(1);
		CHECK(b1[0]->n_force == 1 && approx(b1[0]->force[0], 4.0f) && approx(b1[0]->force[1], 1.4f) && approx(b1[0]->force[2], 0.0f) && b1[0]->force_mode == 2 && b1[0]->force_wake == 1 &&
			b1[1]->n_force == 0, "the body 0.3 m ahead of the walking hero: addForce((4, 1.4, 0), NX_VELOCITY_CHANGE, wake); the far bodies not");
		update(); frame(1);
		CHECK(b1[0]->n_force == 1, "same game time: no second kick (0.15 s per corpse)");
		gtime += 0.2f; frame(1); update(); frame(1);
		CHECK(b1[0]->n_force == 2 && g_fk_int3 == 0, "0.2 s later: kicked again; no body method on a body-less actor");
		draw("", "", true);
		CHECK(drew("Movable bodies: 2 (frozen: 1"), "panel: movable / frozen corpse counts");
		cap->vel[0] = 0.0f; gtime += 0.2f; frame(1); update(); frame(1); // build 8 (B7): the hero stands still beside the body
		CHECK(b1[0]->n_force == 2, "build 8 (B7): a standing hero (capsule speed 0) does not kick the body beside him");
		cap->vel[0] = 3.0f;
		untick("Kick dead bodies when you walk into them (experimental)");
		update(); frame(1);
		CHECK(b1[0]->n_force == 2, "box off: no more kicks");
	}

	printf("  -- physics gun (experimental)\n");
	{
		for (int i = 0; i < 2; ++i) { b2[i]->pos[0] = 15.0f; b2[i]->pos[1] = 1.7f; b2[i]->pos[2] = 1.0f + 0.5f * i; }
		log_mark();
		draw("Gun: grab", "", true); frame(1);
		CHECK(!drew("(Gun: grab)"), "no grab button before the gun box is ticked");
		tick("Physics gun (experimental)");
		sc->nray = 0;
		draw("Gun: grab", "", true); frame(1); update(); frame(1);
		CHECK(sc->nray == 2 && sc->ray_type[0] == 1 && sc->ray_groups[0] == 0xFFFFFFFFu && approx(sc->ray_max[0], 30.0f) && sc->ray_type[1] == 2 &&
			sc->ray_groups[1] == 0xFFF00428u && approx(sc->ray_max[1], 20.0f), "grab: static ray (30 m) first, then the dynamic ray limited to the wall distance (20 m), groups 0xFFF00428");
		CHECK(log_has("Gun: grabbed 0x") && log_has("(2 bodies, group 10, 60 kg) at 4.0 m."), "grabbed the corpse under the crosshair: all its bodies (logged)");
		update(); frame(1);
		CHECK(approx(b2[0]->vel[2], -3.0f) && approx(b2[1]->vel[2], -3.0f) && b2[0]->n_wake >= 1 && b2[0]->n_setang >= 1,
			"hold: (C + F x 4 - centroid) x 12 = (0, 0, -3) on every body, wakeUp, spin stopped");
		// 0.2.0-preview22: turning and distance (camera: identity view, forward +z, right +x, up +y)
		{
			log_mark();
			const int sa0 = b2[0]->n_setang;
			draw("Turn right##pg", "", true); frame(1); update(); frame(1);
			const float wy = -2.617994f; // 15 degrees x 10 /s, negative about +y here
			CHECK(log_has("Gun: turning 0x") && log_has("it keeps the orientation you give it until you let go.") && b2[0]->n_setang > sa0 &&
				approx(b2[0]->ang[0], 0.0f) && approx(b2[0]->ang[2], 0.0f) && fabsf(b2[0]->ang[1] - wy) < 0.01f && approx(b2[1]->ang[1], b2[0]->ang[1]),
				"preview22: 'Turn right': the held bodies get w = 15 degrees x 10 /s about the vertical (%.3f rad/s about y; the side facing the camera "
				"moves right), every body the same", b2[0]->ang[1]);
			// a rigid turn: v = u + w x r for a body 0.25 m in front of / behind the centroid
			const float r0z = b2[0]->pos[2] - 0.5f * (b2[0]->pos[2] + b2[1]->pos[2]);
			CHECK(fabsf(b2[0]->vel[0] - (b2[0]->ang[1] * r0z)) < 0.01f, "preview22: each body also gets w x r (a ragdoll turns as one piece)");
			draw("Farther##pg", "", true); frame(1); update(); frame(1);
			draw("", "", true);
			CHECK(drew(" at 4.5 m."), "preview22: 'Farther': the hold distance 4.0 -> 4.5 m");
			draw("Closer##pg", "", true); frame(1); update(); frame(1);
		}
		draw("Gun: throw", "", true); frame(1); update(); frame(1);
		CHECK(approx(b2[0]->vel[2], 20.0f) && approx(b2[1]->vel[2], 20.0f) && log_has("Gun: thrown at 20 m/s."), "throw: F x 20 m/s, released");
		// a hero's own ragdoll body: refused
		const uintptr_t hv = make_entity(cls_other, 0x200);
		uintptr_t rh = 0;
		FkActor *bh = fk_body(rh, 15.0f, 1.7f, 2.0f, 2, 1, 10.0f, 3);
		fk_attach(hv, { rh });
		at<uint32_t>(mem(ror) + 0x24) = (uint32_t)hv;
		sc->dy_shape = bh->shapes[0]; sc->dy_group = 3;
		draw("Gun: grab", "", true); frame(1); update(); frame(1);
		CHECK(log_has("Gun: that is a hero's body; not grabbed.") && bh->n_setvel == 0, "the hero's own body: refused");
		at<uint32_t>(mem(ror) + 0x24) = 0;
		// a living enemy on the floor: refused unless the box is ticked
		const uintptr_t av = make_entity(cls_other, 0x200);
		at<uint32_t>(mem(eA) + 0x24) = (uint32_t)av;
		fk_attach(av, { rh });
		draw("Gun: grab", "", true); frame(1); update(); frame(1);
		CHECK(log_has("Gun: that one is alive (tick 'Also living enemies on the floor' to allow it); not grabbed."), "a living enemy: refused by default");
		at<uint32_t>(mem(eA) + 0x24) = 0;
		// the capsule (group 1) is not in the gun's groups: nothing
		sc->dy_shape = cap->shapes[0]; sc->dy_group = 1;
		draw("Gun: grab", "", true); frame(1); update(); frame(1);
		CHECK(log_has("Gun: nothing under the crosshair (static hit at 20.0 m)."), "capsules are never hit (group 1 not in 0xFFF00428)");
		// auto-drop when the held corpse stays more than 12 m behind for 0.5 s
		sc->dy_shape = b2[0]->shapes[0]; sc->dy_group = 10;
		draw("Gun: grab", "", true); frame(1); update(); frame(1);
		for (FkActor *a : b2) a->pos[2] = 40.0f;
		gtime += 0.3f; frame(1); update(); frame(1);
		gtime += 0.3f; frame(1); update(); frame(1);
		gtime += 0.3f; frame(1); update(); frame(1);
		CHECK(log_has("Gun: dropped (it stayed more than 12 m behind for 0.5 s)."), "auto-drop: more than 12 m behind for 0.5 s");
		// 0.2.0-preview16: the gun in photo mode: left click grabs, frozen = moved in one piece, right click throws
		{
			for (int i = 0; i < 2; ++i) { b2[i]->pos[0] = 15.0f; b2[i]->pos[1] = 1.7f; b2[i]->pos[2] = 1.0f + 0.5f * i; }
			// a view camera for photo mode (SceneNode +0x294): identity orientation at the hero, FOV 60
			const uintptr_t pcam = make_entity(cls_other, 0x200), phv = heap(8);
			static const float kM[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 15.0f, 1.7f, -3.0f, 1 };
			memcpy(reinterpret_cast<void *>(pcam + 0x58), kM, sizeof(kM));
			at<float>(pcam + 0x134) = 60.0f; at<float>(pcam + 0x138) = 0.05f; at<float>(pcam + 0x13C) = 1000.0f; at<float>(pcam + 0xB0) = 1.0f;
			at<uint32_t>(phv) = (uint32_t)pcam; at<uint32_t>(scene + 0x294) = (uint32_t)phv;
			tick("Allow photo mode (experimental)");
			log_mark();
			draw("Photo mode: start", "", true); frame(1); update(); frame(1); update(); frame(1);
			const bool pon = log_has("Photo mode: ON");
			CHECK(pon, "photo mode on for the gun test");
			if (pon)
			{
				CHECK(log_has("for the physics gun's crosshair in photo mode."), "build 16: the crosshair's drawing path registered (photo mode + gun)");
				set_key(VK_LBUTTON, 1); frame(1); set_key(VK_LBUTTON, 0); frame(1); update(); frame(1);
				CHECK(log_has("Gun: grabbed 0x") && !log_has("Gun: refused"), "build 16: left click in photo mode grabs the body under the crosshair");
				tick("Freeze the game now (also by hotkey; stays frozen when this menu closes)");
				const int sp0 = b2[0]->n_setpos;
				g_cam_calls.clear();
				update(); frame(1); update(); frame(1);
				CHECK(b2[0]->n_setpos >= sp0 + 1 && approx(b2[0]->vel[0], 0.0f) && approx(b2[0]->vel[2], 0.0f),
					"build 16: frozen: the held body is moved (setGlobalPosition, velocity 0), not pushed");
				bool node_moved = false;
				for (const CamCall &cc2 : g_cam_calls) node_moved |= cc2.fn == 0 && cc2.self == (uint32_t)k2;
				CHECK(node_moved, "build 19: frozen: the character's node moves with its held bodies (Transform::SetWorldPos)");
				// 0.2.0-preview22: frozen: 'Tilt up' turns every body about the centroid, positions and orientations (setGlobalOrientationQuat)
				{
					for (FkActor *a : b2) a->quat[0] = a->quat[1] = a->quat[2] = 0.0f, a->quat[3] = 1.0f;
					const int sq0 = b2[0]->n_setquat;
					const float sep0 = b2[1]->pos[2] - b2[0]->pos[2];
					draw("Tilt up##pg", "", true); frame(1); update(); frame(1);
					const float s = sinf(0.1308997f), cq = cosf(0.1308997f);
					const float sep[3] = { b2[1]->pos[0] - b2[0]->pos[0], b2[1]->pos[1] - b2[0]->pos[1], b2[1]->pos[2] - b2[0]->pos[2] };
					CHECK(b2[0]->n_setquat == sq0 + 1 && b2[1]->n_setquat >= 1 && fabsf(b2[0]->quat[0] - s) < 1e-3f && fabsf(b2[0]->quat[3] - cq) < 1e-3f &&
						fabsf(b2[0]->quat[1]) < 1e-4f && fabsf(b2[0]->quat[2]) < 1e-4f,
						"preview22: frozen 'Tilt up': each body's orientation turned 15 degrees about the camera's right axis (%.4f %.4f %.4f %.4f)",
						b2[0]->quat[0], b2[0]->quat[1], b2[0]->quat[2], b2[0]->quat[3]);
					CHECK(fabsf(sqrtf(sep[0] * sep[0] + sep[1] * sep[1] + sep[2] * sep[2]) - fabsf(sep0)) < 1e-3f && fabsf(sep[1]) > 0.05f,
						"preview22: frozen 'Tilt up': the bodies keep their distance and the pair now slopes (dy %.3f)", sep[1]);
				}
				untick("Freeze the game now (also by hotkey; stays frozen when this menu closes)");
				set_key(VK_RBUTTON, 1); frame(1); set_key(VK_RBUTTON, 0); frame(1); update(); frame(1);
				CHECK(log_has("Gun: thrown at 20 m/s."), "build 16: right click in photo mode throws");
				draw("Photo mode: stop", "", true); frame(1); update(); frame(1);
			}
			untick("Allow photo mode (experimental)");
			at<uint32_t>(scene + 0x294) = 0;
		}
		untick("Physics gun (experimental)");
	}

	printf("  -- noclip / fly (experimental)\n");
	{
		cap->pos[0] = 15.0f; cap->pos[1] = 0.9f; cap->pos[2] = 0.0f; cap->vel[0] = 0.0f; cap->bflags = 0; cap->aflags = 0;
		const int r0 = cap->n_braise;
		log_mark();
		draw("Noclip / fly: on", "", true); frame(1);
		CHECK(drew("(Noclip / fly: on) (disabled)") && !log_has("Noclip on"), "without the allow box: the button is greyed out, nothing happens");
		tick("Allow noclip / fly (experimental)");
		draw("Noclip / fly: on", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0x7F && cap->aflags == 1 && cap->n_braise == r0 + 7 && log_has("Noclip on (flags raised: gravity 1, frozen 0x7E, collision 1; at 15.00, 0.90, 0.00)."),
			"noclip on: DISABLE_GRAVITY + the six FROZEN bits (one call each) + DISABLE_COLLISION (logged)");
		set_key('W', 1); frame(1); update(); frame(1); set_key('W', 0);
		CHECK(approx(cap->pos[2], 0.4f) && approx(cap->pos[0], 15.0f) && approx(cap->vel[2], 0.0f), "W for one update (8 m/s x 0.05 s): 0.4 m along the camera's forward, velocity 0");
		log_mark();
		tick("Allow photo mode (experimental)");
		draw("Photo mode: start", "", true); frame(1);
		CHECK(log_has("Photo mode: refused (noclip / fly is on and uses the same keys (turn it off first)).") && !log_has("Photo mode: on"),
			"photo mode refused while noclip is on (both read W A S D / C / Shift, the photo camera would steer the flight)");
		untick("Allow photo mode (experimental)");
		cap->pos[0] += 1.0f; update(); frame(1);
		CHECK(cap->bflags == 0 && cap->aflags == 0 && log_has("Noclip stopped: the game moved the hero (1.00 m); flags restored."), "the game moved the capsule 1 m: stopped, flags back");
		cap->pos[0] = 15.0f; cap->pos[2] = 0.0f;
		cap->bflags = 0x1; // gravity already off by the game
		draw("Noclip / fly: on", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0x7F && log_has("Noclip on (flags raised: gravity 0, frozen 0x7E"), "a flag the game set itself is not raised again");
		draw("Noclip / fly: off", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0x1 && cap->aflags == 0 && log_has("Noclip off at (15.00, 0.90, 0.00); flags restored."), "off: only the add-on's flags cleared (gravity stays off)");
		cap->bflags = 0;
		// through a wall (z 2 .. 3), then off inside it: back to the newest free spot
		sc->wall_z0 = 2.0f; sc->wall_z1 = 3.0f;
		draw("Noclip / fly: on", "", true); frame(1); update(); frame(1);
		set_key('W', 1);
		for (int i = 0; i < 6; ++i) { gtime += 0.3f; frame(1); update(); frame(1); }
		set_key('W', 0);
		CHECK(approx(cap->pos[2], 2.4f) && cap->bflags == 0x7F, "flew into the wall (z 2.4)");
		draw("Noclip / fly: off", "", true); frame(1); update(); frame(1);
		CHECK(approx(cap->pos[2], 1.6f) && cap->bflags == 0 && cap->aflags == 0 && log_has("Noclip off at (15.00, 0.90, 1.60); flags restored.") && sc->ov_types == 1 &&
			sc->ov_groups == 0x21 && approx(sc->ov_radius, 0.40f), "off inside the wall: moved back to the last free spot (z 1.6) first; overlap test static shapes, world groups 0 and 5 (0x21), r 0.40");
		cap->pos[2] = 2.5f;
		draw("Noclip / fly: on", "", true); frame(1); update(); frame(1);
		draw("Noclip / fly: off", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0x7F && log_has("You are inside a wall: fly to open space, then turn noclip off."), "inside a wall with no free spot known: stays on, says so");
		sc->wall_z0 = 1000.0f; sc->wall_z1 = 1001.0f;
		draw("Noclip / fly: off", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0, "out of the wall: off");
		// forced off ('Allow noclip' unticked / Switch everything off) inside a wall: the same wall check (0.2.0-preview6 review fix)
		sc->wall_z0 = 2.0f; sc->wall_z1 = 3.0f; cap->pos[2] = 2.5f;
		draw("Noclip / fly: on", "", true); frame(1); update(); frame(1);
		log_mark();
		untick("Allow noclip / fly (experimental)"); frame(1); update(); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0x7F && cap->aflags == 1 && log_has("Noclip stays on: it was switched off while you are inside a wall and no free spot is known."),
			"forced off inside a wall with no free spot known: noclip stays on (collision would push the hero out or drop him), says so once");
		sc->wall_z0 = 1000.0f; sc->wall_z1 = 1001.0f;
		frame(1); update(); frame(1);
		CHECK(cap->bflags == 0 && cap->aflags == 0 && log_has("Noclip off (switched off) at (15.00, 0.90, 2.50); flags restored."),
			"out of the wall (box still off): it ends by itself, flags restored (logged)");
		tick("Allow noclip / fly (experimental)");
		// fly mode: gravity only, velocity control
		tick("Fly, walls stop me##fly");
		const int sp = cap->n_setpos;
		draw("Noclip / fly: on", "", true); frame(1); update(); frame(1);
		set_key('W', 1); set_key(VK_SHIFT, 1); frame(1); update(); frame(1); set_key('W', 0); set_key(VK_SHIFT, 0);
		CHECK(cap->bflags == 0x1 && cap->aflags == 0 && approx(cap->vel[2], 24.0f) && cap->n_setpos == sp && log_has("Fly on (flags raised: gravity 1, frozen 0x00, collision 0"),
			"fly: only DISABLE_GRAVITY; W + Shift = 8 x 3 m/s velocity, no position writes");
		draw("Noclip / fly: off", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0 && log_has("Fly off at"), "fly off: gravity back");
		untick("Fly, walls stop me##fly");
		CHECK(g_fk_int3 == 0, "no body method on a body-less actor during the whole physics test so far");
	}

	// 0.2.0-preview20 (TODO 1m): the corpses' AI brains (CharacterAIBrain, script class global 0xE16C14), each with a Kaim entity in
	// the AI world (+0x58 -> +0x98 bit 0) holding a profile slot (+0x64)
	const uintptr_t cls_brain = make_class(0);
	at<uint32_t>(0x00E16C14) = (uint32_t)cls_brain;
	auto mk_brain = [&](uintptr_t k) {
		const uintptr_t br = make_entity(cls_brain, 0x100), ke = heap(0x100);
		at<uint32_t>(br + 0x58) = (uint32_t)ke; at<uint8_t>(ke + 0x98) = 1; at<uint32_t>(ke + 0x64) = (uint32_t)heap(0x40);
		at<uint32_t>(mem(k) + 0x0C) = (uint32_t)br;
		return br;
	};
	const uintptr_t brain1 = mk_brain(k1);
	mk_brain(k2);
	uint8_t setprop_orig[5];
	memcpy(setprop_orig, reinterpret_cast<void *>(0x00510737), 5);
	{
		DWORD o1 = 0, o2 = 0;
		VirtualProtect(reinterpret_cast<void *>(0x00510737), 5, PAGE_EXECUTE_READWRITE, &o1);
		put_jmp(0x00510737, &fake_setprop); // the start-up signature check has run
		VirtualProtect(reinterpret_cast<void *>(0x00510737), 5, o1, &o2);
	}
	uint8_t release_orig[5];
	memcpy(release_orig, reinterpret_cast<void *>(0x00483DE4), 5);
	{
		// 0.2.0-preview25: the release stand-in; the AIWorldNode global 0xE13878 stays 0 until the release test (as before the level loads)
		DWORD o1 = 0, o2 = 0;
		VirtualProtect(reinterpret_cast<void *>(0x00483DE4), 5, PAGE_EXECUTE_READWRITE, &o1);
		put_jmp(0x00483DE4, reinterpret_cast<void (*)()>(&fake_release));
		VirtualProtect(reinterpret_cast<void *>(0x00483DE4), 5, o1, &o2);
		at<uint32_t>(0x00E13878) = 0;
	}
	printf("  -- corpse manager (keep ragdolls on): LOD release, event 207\n");
	{
		sbh_calls.clear();
		log_mark();
		fk_notdead_e = (uint32_t)k3; // 0.2.0-preview21 (audit C-1): K3 answers "not in StateDead"
		tick("Keep dead bodies as ragdolls (experimental)");
		hupd(6);
		fk_notdead_e = 0;
		int lod = 0, ev = 0;
		for (const SbhCall &c : sbh_calls)
		{
			uint32_t a0; memcpy(&a0, &c.a[0], 4);
			if (c.hash == 0x7AFFB503 && c.self == (uint32_t)lodc && a0 == (uint32_t)k1) ++lod;
			if (c.hash == 0x05A20A45) ++ev;
		}
		CHECK(lod == 0 && ev == 0, "build 17: dead K1 in the LOD list: nothing at first sight (no command_unregister_enemy, no trigger event)");
		// 0.2.0-preview16: one "new body" line per corpse (TODO 1e) and the root / visual place against the bodies (TODO 1d)
		{
			const std::string t = log_text().substr(g_log_mark);
			size_t nb = 0;
			for (size_t q = t.find("Ragdolls: new body 0x"); q != std::string::npos; q = t.find("Ragdolls: new body 0x", q + 1)) ++nb;
			char w1[80];
			snprintf(w1, sizeof(w1), "Ragdolls: new body 0x%08X ", (unsigned)k1);
			CHECK(nb == 4 && log_has(w1) && log_has(", placeholder 0, 2 physics bodies)."), "build 16: one 'new body' line per corpse (4), K1 with its 2 physics bodies (%u)", (unsigned)nb);
			draw("", "", true);
			CHECK(!drew("Ragdolls: new body 0x") && !drew("Ragdolls: body 0x"),
				"the corpse manager's 'Ragdolls:' lines go to the log only, not into the Noclip / fly status line");
			{
				int sdq = 0;
				for (const SbhCall &c : sbh_calls) sdq += c.hash == 0x83FE2A87;
				char w3[80];
				snprintf(w3, sizeof(w3), "Ragdolls: new body 0x%08X ", (unsigned)k3);
				const size_t q3 = t.find(w3), e3 = q3 == std::string::npos ? q3 : t.find('\n', q3);
				CHECK(sdq == 4 && q3 != std::string::npos && t.substr(q3, e3 - q3).find("; not in StateDead).") != std::string::npos &&
					t.find("; not in StateDead") == t.rfind("; not in StateDead"),
					"preview21 (review C-1): command_is_in_state_dead (0x83FE2A87) asked once per new body (%d); K3's line says it is not in StateDead", sdq);
			}
			const float r0[3] = { at<float>(k1 + game::kNode_WorldPos), at<float>(k1 + game::kNode_WorldPos + 4), at<float>(k1 + game::kNode_WorldPos + 8) };
			const float c0[3] = { fk_cy(b1, 0), fk_cy(b1, 1), fk_cy(b1, 2) };
			at<float>(k1 + game::kNode_WorldPos) = r0[0] + 30.0f; // the node drifted far from its bodies (a fling)
			g_cam_calls.clear();
			log_mark();
			draw("Bring bodies to me", "", true); frame(1); update(); frame(1);
			const CamCall *n1 = nullptr;
			for (const CamCall &c : g_cam_calls) if (c.fn == 0 && c.self == (uint32_t)k1) n1 = &c;
			const float want[3] = { fk_cy(b1, 0) + (r0[0] - c0[0]), fk_cy(b1, 1) + (r0[1] - c0[1]), fk_cy(b1, 2) + (r0[2] - c0[2]) };
			CHECK(n1 && approx(n1->a[0], want[0]) && approx(n1->a[1], want[1]) && approx(n1->a[2], want[2]) && log_has(" back to their place against the body when it went limp,"),
				"build 16: Bring puts K1's node back to its place against the bodies when it was first seen (not the 2 m guess), although it drifted 30 m");
		}
		gtime += 3.1f; hupd(6);
		ev = 0;
		lod = 0;
		bool args_ok = true;
		for (const SbhCall &c : sbh_calls)
		{
			uint32_t a0; memcpy(&a0, &c.a[0], 4);
			if (c.hash == 0x7AFFB503 && c.self == (uint32_t)lodc && a0 == (uint32_t)k1) ++lod;
		}
		CHECK(lod == 1, "build 17: 3 s later, K1's bodies limp: one command_unregister_enemy(K1) to the LOD control");
		{
			int dz = 0, dz_other = 0, en = 0;
			bool noargs = true, order = true, en_zero = true;
			for (const SbhCall &c : sbh_calls)
			{
				if (c.hash == 0x2708ACBA && c.self == (uint32_t)brain1)
				{
					uint32_t v; memcpy(&v, &c.a[0], 4);
					++en, en_zero &= v == 0;
				}
				if (c.hash == 0x0D645E53)
				{
					if (c.self == (uint32_t)brain1) ++dz, noargs &= !c.has_args, order &= en == 1;
					else ++dz_other;
				}
			}
			CHECK(en == 1 && en_zero && order, "preview21 (review W-3): K1's brain node gets enabled = 0 (0x2708ACBA, SetPropertyByHash 0x510737) once, "
				"before the deactivate, as CharacterRoot.DisableSubSystems 0x6763E7 does");
			CHECK(dz == 1 && noargs, "preview20 (TODO 1m): at the same moment CharacterAIBrain.command_deactivate (0x0D645E53, no args) to K1's m_eaibrain "
				"(members +0x0C), as DeleteCharacterRootFragment 0x67625B sends it");
			CHECK(dz_other == 1, "preview20: K2's brain gets it too; K3 / K4 have no brain: nothing sent (%d)", dz_other);
		}
		for (const SbhCall &c : sbh_calls)
			if (c.hash == 0x05A20A45)
			{
				int32_t id; uint32_t e, z; float f;
				memcpy(&id, &c.a[0], 4); memcpy(&e, &c.a[1], 4); memcpy(&z, &c.a[2], 4); memcpy(&f, &c.a[3], 4);
				args_ok &= c.self == (uint32_t)gec && id == 207 && z == 0 && f == 0.0f;
				++ev;
			}
		CHECK(ev == 3 && args_ok, "3 s later: event 207 {207, corpse, 0, 0.0, 0} to GameEventCtrl once per limp corpse (3; build 17: the one with a "
			"kinematic body waits)");
		gtime += 7.0f; hupd(6);
		ev = 0;
		for (const SbhCall &c : sbh_calls) ev += c.hash == 0x05A20A45;
		CHECK(ev == 4, "build 17: 10 s after first sight the corpse with a kinematic body is released too (4 events in all)");
		hupd(12);
		ev = 0;
		for (const SbhCall &c : sbh_calls) ev += c.hash == 0x05A20A45;
		CHECK(ev == 4, "never twice");
		at<int32_t>(mem(k2) + 0x198) = 1; // the game shut K2 down
		hupd(6);
		draw("", "", true);
		CHECK(drew("ragdolls kept 3") && log_has(" is no longer a dead enemy, "), "a corpse the game shut down (placeholder 1) is forgotten (build 16: logged)");
		at<int32_t>(mem(k2) + 0x198) = 0;
	}

	printf("  -- preview20: AI slots of kept bodies (summary, failed deactivate, the 16-body fallback)\n");
	{
		// the fake SendByHash does not run the engine: K1 / K2's Kaim entities are still in the world 2 s after the send
		gtime += 2.5f; hupd(6);
		at<uint32_t>(brain1 + 0x58) = 0; // 0.2.0-preview25: K1's entity went back to the stock (the brain no longer has one)
		hupd(6);
		log_mark();
		draw("Write one status line now", "", false); frame(1);
		CHECK(log_has(" brains=2(none 2 failed 2 hold 1 max 2 noslot 0 suspended 0 notdead 1 freed 0 stock -1)"),
			"STATUS phys: 2 deactivates sent (K3 / K4 without a brain: none 2), both still in the AI world 2 s later (failed 2, the fake does not run the "
			"engine), K1's entity given back since: holding 1, most 2; no living enemy without a slot; one body not in StateDead (K3, read only); "
			"preview25: no AIWorldNode (0xE13878 = 0): nothing given back by the add-on, stock -1");
		// a living enemy whose Kaim entity is in the world without a profile slot (+0x64 = 0): counted
		{
			const uintptr_t br = mk_brain(eA);
			at<uint32_t>(at<uint32_t>(br + 0x58) + 0x64) = 0;
			hupd(6);
			log_mark();
			draw("Write one status line now", "", false); frame(1);
			CHECK(log_has(" noslot 1 "), "a living enemy in the AI world without a profile slot: noslot 1");
			at<uint32_t>(mem(eA) + 0x0C) = 0;
		}
		CHECK(code_is(0x006BB843, game::kNop6, 6), "below 16 holding: StateDead stays patched");
		// sixteen more kept bodies whose brains stay in the AI world: PH-3 is taken off (the bodies shut down by the game's rules)
		std::vector<uintptr_t> act = { ror, nite, eA, eB, eC, eD, eE, eF, k1, k2, k3, k4 };
		for (int i = 0; i < 16; ++i)
		{
			const uintptr_t k = mk_enemy(33, 0.0f);
			mk_brain(k);
			act.push_back(k);
		}
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(std::vector<uintptr_t>(act.begin(), act.end()));
		log_mark();
		hupd(6); frame(1); hupd(6); frame(1);
		CHECK(code_is(0x006BB843, game::kNop6, 6) && !log_has("StateDead restored"),
			"preview21 (review W-1): 16 fresh bodies in their first 3 s hold an entry by design: no fallback");
		gtime += 3.1f; hupd(6); frame(1);   // released: enabled 0 + deactivate sent (the fake does not run the engine)
		gtime += 2.5f; hupd(6); frame(1); hupd(6); frame(1);
		CHECK(log_has("16 or more kept bodies still hold an AI slot after the add-on switched their brains off (the level has 34; enemies past that "
			"never wake up); StateDead restored") &&
			code_is(0x006BB806, game::kSigDeadRest.bytes, 16) && code_is(0x006BB83D, game::kSigDeadUber.bytes, 16),
			"16 or more kept bodies holding a slot: StateDead restored (logged), the box stays ticked");
		draw("", "", true);
		CHECK(drew("[x] Keep dead bodies as ragdolls (experimental)"), "the box stays ticked while the fallback runs");
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA, eB, eC, eD, eE, eF, k1, k2, k3, k4 });
		untick("Keep dead bodies as ragdolls (experimental)"); frame(1);
		tick("Keep dead bodies as ragdolls (experimental)"); frame(1);
		CHECK(code_is(0x006BB843, game::kNop6, 6), "unticked and ticked again: patched again at once");
		// 0.2.0-preview22 (TODO 1m): at 24 kept bodies one AI visibility snapshot (per hero its visible enemies, per living character the
		// links from its brain to the Kaim entity); the fake SendByHash answers no list, so the heroes show -1
		{
			std::vector<uintptr_t> act2 = { ror, nite, eA, eB, eC, eD, eE, eF, k1, k2, k3, k4 };
			for (int i = 0; i < 20; ++i)
				act2.push_back(mk_enemy(33, 0.0f)); // no brain: nothing for the 16-body fallback to count
			const uintptr_t brB = mk_brain(eB);
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(act2);
			log_mark();
			hupd(6); frame(1); hupd(6); frame(1);
			char wB[64];
			snprintf(wB, sizeof(wB), " 0x%08X ", (unsigned)eB);
			const std::string t = log_text().substr(g_log_mark);
			const size_t qB = t.find(wB);
			const std::string lB = qB == std::string::npos ? "" : t.substr(qB, t.find('\n', qB) - qB);
			CHECK(log_has("AI visibility probe at 2") && log_has(" kept bodies: AI world ") && log_has(" profile pool ") &&
				lB.find("| brain 0x") != std::string::npos && lB.find(" world 1 profile 0x") != std::string::npos && lB.find("seen by hero 0 -1, hero 1 -1") != std::string::npos,
				"preview22: AI visibility probe at 24+ kept bodies: header, a line for living eB with its brain and Kaim entity (in the world, profile) and "
				"'not answered' (-1) for the heroes' lists");
			hupd(6); frame(1);
			CHECK(count_of(log_text().substr(g_log_mark), "AI visibility probe at ") == 1, "preview22: one snapshot per 2 kept bodies, not every scan");
			at<uint32_t>(mem(eB) + 0x0C) = 0;
			(void)brB;
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA, eB, eC, eD, eE, eF, k1, k2, k3, k4 });
		}
		// 0.2.0-preview25 (TODO 1m, the cause): with the AIWorldNode there, a kept body's brain gives its Kaim entity back to the stock
		// right after the deactivate (0x483DE4, as the brain's destructor does); the brain then holds nothing and never counts as failed
		{
			const uintptr_t aw = heap(0x100);
			at<uint32_t>(aw + 0xE0) = 0x40000003; // 3 left; the top byte is a flag (count & 0xFFFFFF)
			at<uint32_t>(0x00E13878) = (uint32_t)aw;
			const uintptr_t kR = mk_enemy(33, 0.0f), brR = mk_brain(kR);
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA, eB, eC, eD, eE, eF, k1, k2, k3, k4, kR });
			sbh_calls.clear();
			hupd(6); frame(1);
			gtime += 3.1f; hupd(6); frame(1);
			int dz = -1, rel = -1, i = 0, nrel = 0;
			for (const SbhCall &c : sbh_calls)
			{
				if (c.self == (uint32_t)brR && c.hash == 0x0D645E53) dz = i;
				if (c.hash == 0x00483DE4) { ++nrel; if (c.self == (uint32_t)brR) rel = i; }
				++i;
			}
			CHECK(dz >= 0 && rel > dz && nrel == 1 && at<uint32_t>(brR + 0x58) == 0 && (at<uint32_t>(aw + 0xE0) & 0xFFFFFF) == 4,
				"preview25: the new body's brain: deactivate, then the release 0x483DE4 (once, only that brain: the others hold no entity or "
				"were sent before); its entity is back in the stock (3 -> 4)");
			gtime += 2.5f; hupd(6); frame(1);
			log_mark();
			draw("Write one status line now", "", false); frame(1);
			CHECK(log_has(" freed 1 stock 4)"), "preview25: STATUS: 1 entity given back, 4 left in the stock (flag byte masked off)");
			at<uint32_t>(0x00E13878) = 0;
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA, eB, eC, eD, eE, eF, k1, k2, k3, k4 });
		}
		{
			DWORD o1 = 0, o2 = 0;
			VirtualProtect(reinterpret_cast<void *>(0x00483DE4), 5, PAGE_EXECUTE_READWRITE, &o1);
			put(0x00483DE4, release_orig, 5);
			VirtualProtect(reinterpret_cast<void *>(0x00483DE4), 5, o1, &o2);
		}
		{
			DWORD o1 = 0, o2 = 0;
			VirtualProtect(reinterpret_cast<void *>(0x00510737), 5, PAGE_EXECUTE_READWRITE, &o1);
			put(0x00510737, setprop_orig, 5);
			VirtualProtect(reinterpret_cast<void *>(0x00510737), 5, o1, &o2);
		}
	}

	printf("  -- 'Switch everything off' with noclip on and patches in place\n");
	{
		tick("Keep dead bodies when the game tidies up an area (experimental)");
		draw("Noclip / fly: on", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0x7F && code_is(0x006BB843, game::kNop6, 6) && at<uint8_t>(0x0068F295) == 0xE9, "noclip on, both patches in place");
		log_mark();
		draw("Switch everything off", "", true); frame(1); update(); frame(1);
		CHECK(cap->bflags == 0 && cap->aflags == 0 && log_has("Noclip off (switched off) at (") && log_has("; flags restored.") && code_is(0x006BB806, game::kSigDeadRest.bytes, 16) &&
			code_is(0x006BB83D, game::kSigDeadUber.bytes, 16) && code_is(0x0068F291, game::kSigCharDeactivate.bytes, 16), "switched off: flags back after the update, code bytes back at once");
		draw("", "", true);
		CHECK(drew("[ ] Keep dead bodies as ragdolls (experimental)") && drew("[ ] Keep dead bodies when the game tidies up an area (experimental)") &&
			drew("[ ] Allow moving dead bodies (experimental)") && drew("[ ] Kick dead bodies when you walk into them (experimental)") && drew("[ ] Physics gun (experimental)") &&
			drew("[ ] Allow noclip / fly (experimental)") && log_has("Physics: every physics box off"), "every physics box unticked (logged)");
	}

	printf("  -- level change clears the stand trail; a changed StateDead site disables only that feature\n");
	{
		const uintptr_t lsc2 = make_entity(cls_other, 0x40);
		at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc2; frame(1);
		log_mark();
		draw("Bring enemies to me", "", true); frame(1);
		CHECK(log_has("Bring enemies: refused (no standing spots known yet"), "a new level: the old spots are forgotten");
		at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc; frame(1);
		DWORD old = 0;
		VirtualProtect(reinterpret_cast<void *>(0x006BB820), 1, PAGE_EXECUTE_READWRITE, &old);
		const uint8_t keep = at<uint8_t>(0x006BB820);
		at<uint8_t>(0x006BB820) = 0xCC;
		tick("Keep dead bodies as ragdolls (experimental)");
		CHECK(log_has("Ragdolls: NOT patched: the StateDead code is not as expected any more.") && code_is(0x006BB814, game::kOrigDeadRest, 2), "changed code: refused, nothing written");
		draw("", "", true);
		CHECK(drew("[ ] Keep dead bodies as ragdolls (experimental) (disabled)") && drew("Unavailable: off (the StateDead code is not as expected any more)"),
			"the box is unticked and greyed out with the reason");
		at<uint8_t>(0x006BB820) = keep;
		VirtualProtect(reinterpret_cast<void *>(0x006BB820), 1, old, &old);
	}
	open_overlay(nullptr, true, 0); frame(1); open_overlay(nullptr, false, 0); frame(1); // closing the menu saves the settings file
	CHECK(ini_file_has("launch_recorder=1\r\nbring_max=12\r\nbring_fighting_only=1\r\npersist_ragdolls=0\r\nkeep_corpses=0\r\ncorpse_kick=0\r\nkick_strength=1.00\r\n"
		"gun_throw=20.00\r\ngun_living=0\r\nfly_speed=8.00\r\nfly_mode=0\r\nfly_up=82\r\nfly_down=67\r\n[stats]") &&
		ini_file_has("bring_enemies=\r\nbring_bodies=\r\nstack_bodies=\r\ngun_grab=\r\ngun_throw=\r\nfly=\r\n"),
		"settings file: the physics keys in the one [physics] section, six unbound hotkey slots");
	// back to what the later tests expect
	px_module(0, 0, 0, 0);
	at<uint32_t>(mem(charlib) + 0x14) = keep_play; at<uint32_t>(mem(charlib) + 0x18) = keep_act; at<uint32_t>(mem(charlib) + 0x20) = keep_lod;
	at<uint32_t>(mem(ror) + 0x24) = keep_vis; at<uint32_t>(phys_r + 0x10) = keep_physr_m; at<uint32_t>(phys_r + 0x154) = 0;
	at<uint32_t>(0x00E165AC) = keep_M; at<uint32_t>(ps + 0x30) = keep_ps30; at<float>(0x00E14308) = keep_gdt;
	at<uint32_t>(0x00E171A8) = 0; at<uint32_t>(0x00E15218) = 0; at<uint32_t>(0x00E151D8) = 0;
	at<uint32_t>(game::kWorldLib) = 0; at<float>(killnode + 0x8C) = -5.0f;
	set_pos(ror, 1.5f, 2.5f, -3.0f);
	hp(ror) = 60.0f;
	frame(2);
	// the overlays group leaves the engine log on for the unload test below ('Switch everything off' above turned it off)
	tick("Capture engine messages (re-enables 212 compiled-out prints; experimental)");
}
