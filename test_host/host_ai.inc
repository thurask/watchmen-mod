// host_ai.inc - 0.2.0-preview6 ai_heroes group: the self-test block (included inside selftest() in host.cpp, after the physics
// group's block). Fake game objects at the real addresses plus the fake code of host_ai_fakes.inc; NOT the game.
printf("== 0.2.0-preview6 ai_heroes group: practice, dance, clear room, reset fight, hero speed, swap, weapons, scenes, stats, probes\n");
{
	CHECK(log_text().find(", ai react gate ok, stats sinks ok, kill sequence ok") != std::string::npos,
		"start-up check: the react gate, the three stats sinks and StructType_New / _Destroy match their signatures");
	static const uint8_t react_orig[16] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x3C, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x48, 0x04, 0x53, 0x56 };
	CHECK(code_is(game::kEnemyReact, react_orig, 16) && code_is(game::kLogFinisher, game::kSigLogFinisher.bytes, 16) && code_is(game::kLogCombo, game::kSigLogCombo.bytes, 16) &&
		code_is(game::kAchThrown, game::kSigAchThrown.bytes, 16), "before any ai box: the four sites hold the game's bytes");
	open_overlay(nullptr, false, 0);
	set_fg(1);
	for (int vk = 0; vk < 256; ++vk) set_key(vk, 0);
	// a running level: game mode 1, Bordello (checkpoint 930), not loading, Rorschach the player at (0, 0, 0), Nite Owl 3 m away
	at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 0; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc;
	at<int32_t>(mem(gsc) + 0x24) = 930;
	const uint32_t keep_play = at<uint32_t>(mem(charlib) + 0x14), keep_act = at<uint32_t>(mem(charlib) + 0x18), keep_plib = at<uint32_t>(0x00E171CC);
	const uint32_t keep_lock = at<uint32_t>(mem(pctrl) + 0x9C), keep_wl = at<uint32_t>(game::kWorldLib);
	at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
	at<uint32_t>(mem(charlib) + 0x14) = (uint32_t)make_list({ ror, nite });
	hp(ror) = 60.0f; hp(nite) = 90.0f;
	at<int32_t>(mem(phys_r) + 4) = 0; at<int32_t>(mem(phys_n) + 4) = 0;
	set_pos(ror, 0.0f, 0.0f, 0.0f); set_pos(nite, 3.0f, 0.0f, 0.0f);
	at<uint32_t>(game::kWorldLib) = (uint32_t)worldlib; at<float>(killnode + 0x8C) = -50.0f;
	fk_grapple_phys = 0;
	// the script class table [0xC89EBC]: Enemy (364), TriggerActionCamera (408), WeaponBase (256)
	const uintptr_t ctab = heap(4 * 701);
	at<uint32_t>(game::kScriptClassTable) = (uint32_t)ctab;
	const uintptr_t cls_beh = make_class(0), cls_tour = make_class(0), cls_wpn = make_class(0), cls_beh_other = make_class(0);
	at<uint32_t>(ctab + 364 * 4) = (uint32_t)cls_beh; at<uint32_t>(ctab + 408 * 4) = (uint32_t)cls_tour; at<uint32_t>(ctab + 256 * 4) = (uint32_t)cls_wpn;
	at<uint32_t>(ctab + 365 * 4) = (uint32_t)cls_beh_other;
	// an animation controller for any character: class id, own speed 1.0
	auto mk_ac = [&](uintptr_t e, int32_t cls) {
		const uintptr_t ac = make_entity(cls_other, 0x200);
		at<int32_t>(mem(ac) + game::kACW_ClassId) = cls; at<float>(mem(ac) + game::kACW_CharSpeed) = 1.0f; at<float>(mem(ac) + game::kACW_SpeedFactor) = 1.0f;
		at<uint32_t>(mem(e) + 0x04) = (uint32_t)ac;
		return ac;
	};
	struct AiE { uintptr_t e, handler, beh, ac, fdata; };
	// an enemy with a behaviour handler whose active root behaviour is an Enemy (forced state data block at [[beh+0x10]+4])
	auto mk_ai = [&](int32_t type, int32_t cls, float x, float z) {
		AiE r = {};
		r.e = mk_enemy(type, 100.0f);
		r.handler = make_entity(cls_other, 0x40);
		r.beh = make_entity(cls_beh, 0x80);
		at<uint32_t>(mem(r.beh) + 0x00) = (uint32_t)r.e;
		const uintptr_t fh = heap(16);
		r.fdata = heap(16);
		at<uint32_t>(fh + 4) = (uint32_t)r.fdata;
		at<uint32_t>(mem(r.beh) + game::kEnemy_Forced) = (uint32_t)fh;
		at<uint32_t>(mem(r.handler) + game::kBH_ActiveRoot) = (uint32_t)r.beh;
		at<uint8_t>(r.beh + game::kNode_Enabled) = 1; // build 9: a running (not paused) root behaviour
		at<uint32_t>(mem(r.e) + 0x08) = (uint32_t)r.handler;
		r.ac = mk_ac(r.e, cls);
		const uintptr_t ph = make_entity(cls_other, 0x200);
		at<int32_t>(mem(ph) + 4) = 0;
		at<uint32_t>(mem(r.e) + 0x28) = (uint32_t)ph;
		at<float>(mem(r.e) + game::kCR_MoveHeading) = 0.5f; at<float>(mem(r.e) + game::kCR_FaceHeading) = 1.5f;
		set_pos(r.e, x, 0.0f, z);
		return r;
	};
	const uintptr_t ac_r = mk_ac(ror, 0), ac_n = mk_ac(nite, 1);
	AiE eA = mk_ai(33, 10, 5.0f, 0.0f), eB = mk_ai(33, 3, -6.0f, 2.0f), eS = mk_ai(33, 3, 2.0f, 2.0f), eT = mk_ai(35, 10, 4.0f, 0.0f);
	at<int32_t>(eS.fdata) = 5; // a level script's forced state (FOLLOW_PIVOT)
	AiE eU = mk_ai(33, 5, 8.0f, 0.0f);
	at<uint32_t>(mem(eU.handler) + game::kBH_ActiveRoot) = (uint32_t)make_entity(cls_beh_other, 0x80); // another root behaviour (Underboss / tutorial)
	at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA.e, eB.e, eS.e, eT.e, eU.e });
	std::vector<uint8_t> dummy_args(16, 0);
	auto calls_of = [&](uint32_t self, uint32_t hash) { int n = 0; for (auto &c : sbh_calls) n += c.self == self && c.hash == hash; return n; };
	auto argu = [](const SbhCall &c, int i) { uint32_t v; memcpy(&v, &c.a[i], 4); return v; };
	auto find_call = [&](uint32_t self, uint32_t hash) -> const SbhCall * { for (auto &c : sbh_calls) if (c.self == self && c.hash == hash) return &c; return nullptr; };
	auto index_of = [&](uint32_t self, uint32_t hash) { for (size_t i = 0; i < sbh_calls.size(); ++i) if (sbh_calls[i].self == self && sbh_calls[i].hash == hash) return (int)i; return -1; };
	fk_sbh_profile = ai_sbh;
	frame(2);

	printf("  -- practice mode: the game's AI pause, the react gate, the attack gates for the dummies, health, KillNode, off\n");
	{
		const int react0 = fk_react_body;
		bool bal = false;
		call_h(game::kEnemyReact, eA.beh, dummy_args.data(), &bal);
		CHECK(fk_react_body == react0 + 1 && bal, "practice off: the fake react body runs (stack balanced)");
		log_mark();
		sbh_calls.clear();
		tick("Practice mode: enemies stand still and take hits (experimental)");
		CHECK(at<uint8_t>(game::kEnemyReact) == 0xE9 && at<uint8_t>(game::kEnemyReact + 5) == 0x90 && code_is(game::kEnemyReact + 6, react_orig + 6, 10) &&
			prot_of(game::kEnemyReact) == PAGE_EXECUTE_READ && log_has("Practice: react gate installed: Enemy.command_react_to_attack 0x721958 -> 0x"),
			"first use: react gate E9 rel32 90 at 0x721958, the other 10 signature bytes untouched, page back to PAGE_EXECUTE_READ (logged)");
		CHECK(log_has("Practice mode on: enemies are paused from the next update on (react gate 0x721958 installed; attack gates installed)."), "practice on (logged)");
		CHECK(sbh_calls.empty(), "nothing is sent from 'present'");
		update(); frame(1);
		const int iA1 = index_of((uint32_t)eA.e, game::kHashSetMovement), iA2 = index_of((uint32_t)eA.handler, game::kHashSetPause);
		const SbhCall *mvA = find_call((uint32_t)eA.e, game::kHashSetMovement), *psA = find_call((uint32_t)eA.handler, game::kHashSetPause);
		CHECK(iA1 >= 0 && iA2 == iA1 + 1 && mvA && psA && mvA->a[0] == 0.5f && mvA->a[1] == 1.5f && mvA->a[2] == 0.0f && argu(*psA, 0) == 1,
			"after the update: set_movement(move 0.5, face 1.5, 0) on the enemy, then set_pause(1) on its behaviour handler (the game's own order)");
		CHECK(calls_of((uint32_t)eB.e, game::kHashSetMovement) == 1 && calls_of((uint32_t)eB.handler, game::kHashSetPause) == 1, "the second enemy too");
		CHECK(calls_of((uint32_t)eS.handler, game::kHashSetPause) == 0 && calls_of((uint32_t)eT.handler, game::kHashSetPause) == 0 &&
			calls_of((uint32_t)eU.handler, game::kHashSetPause) == 0 && calls_of((uint32_t)ror, game::kHashSetMovement) == 0 && calls_of((uint32_t)nite, game::kHashSetMovement) == 0,
			"left alone: forced state (script), Twilight Lady (35), another root behaviour, both heroes");
		CHECK(at<float>(mem(eA.e) + 0x68) == 1.0f && at<float>(mem(eS.e) + 0x68) == 0.0f, "dummies can't be knocked out: m_nminhealth 1 (others untouched)");
		draw("", "", true);
		CHECK(drew("Practice: 2 enemies paused, 2 skipped (script), react refused 0, attack starts refused 0."), "status line: 2 paused, 2 skipped (script)");
		const int r1 = fk_react_body;
		call_h(game::kEnemyReact, eA.beh, dummy_args.data(), &bal);
		const bool bal1 = bal;
		CHECK(fk_react_body == r1 && bal1, "react gate: a dummy's react_to_attack returns before the body (no block / dodge / counter), stack balanced");
		call_h(game::kEnemyReact, eS.beh, dummy_args.data(), &bal);
		call_h(game::kEnemyReact, eT.beh, dummy_args.data(), &bal);
		CHECK(fk_react_body == r1 + 2 && bal, "react gate: an untracked enemy and the boss react as usual");
		// attack starts: ExecuteAttack (gate C) refused for a dummy, allowed for the scripted enemy (mood stays default)
		auto logic_of = [&](uintptr_t root) { uintptr_t l = make_entity(cls_other, 0x80); at<uint32_t>(mem(l) + 0x3C) = (uint32_t)root; return l; };
		const int c0 = fk_na_c;
		call_h(game::kExecuteAttack, logic_of(eA.e), dummy_args.data(), &bal);
		CHECK(fk_na_c == c0 && bal, "attack gate C: a dummy's attack start is refused");
		call_h(game::kExecuteAttack, logic_of(eS.e), dummy_args.data(), &bal);
		CHECK(fk_na_c == c0 + 1, "attack gate C: the scripted enemy still attacks (the mood stays as chosen)");
		draw("", "", true);
		CHECK(drew("react refused 1, attack starts refused 1."), "counters on the status line");
		// full health every frame
		hp(eA.e) = 40.0f; frame(1);
		CHECK(hp(eA.e) == 200.0f, "keep dummies at full health: 40 -> 200 (the AI definition's max)");
		// below the KillNode the game's own kill must work
		set_pos(eA.e, 5.0f, -60.0f, 0.0f);
		Sleep(560); update(); frame(1);
		CHECK(at<float>(mem(eA.e) + 0x68) == 0.0f, "below the KillNode: the dummy's own m_nminhealth (0) is back");
		set_pos(eA.e, 5.0f, 0.0f, 0.0f);
		// a level script starts a forced state on a dummy: it is handed back
		at<int32_t>(eB.fdata) = 9;
		sbh_calls.clear();
		Sleep(560); update(); frame(1);
		const SbhCall *rel = find_call((uint32_t)eB.handler, game::kHashSetPause);
		CHECK(rel && argu(*rel, 0) == 0 && log_has("was given a forced state (9) by a level script; it is no longer paused."), "forced state on a dummy: set_pause(0), logged");
		at<int32_t>(eB.fdata) = 0;
		Sleep(560); update(); frame(1); // taken again once the script ends
		{ // build 8 (review B10): a dummy that dies while tracked is handed back before it is forgotten
			const float keep_h = at<float>(mem(eB.e) + 0x64);
			at<float>(mem(eB.e) + 0x68) = 0.0f; // the game's own min health: the add-on set 1 (no_ko) and must put 0 back
			sbh_calls.clear();
			at<float>(mem(eB.e) + 0x64) = 0.0f;
			Sleep(560); update(); frame(1); // the practice scan runs at most twice a second
			const SbhCall *dead = find_call((uint32_t)eB.handler, game::kHashSetPause);
			CHECK(dead && argu(*dead, 0) == 0, "build 8 (B10): the dummy died (health 0, still listed): set_pause(0) sent before it is forgotten");
			at<float>(mem(eB.e) + 0x64) = keep_h;
			Sleep(560); update(); frame(1); // alive again: tracked again
		}
		log_mark();
		sbh_calls.clear();
		untick("Practice mode: enemies stand still and take hits (experimental)");
		CHECK(log_has("Practice mode off: 2 enemies resumed (after the next update)."), "practice off (logged)");
		update(); frame(1);
		const SbhCall *offA = find_call((uint32_t)eA.handler, game::kHashSetPause), *offB = find_call((uint32_t)eB.handler, game::kHashSetPause);
		CHECK(offA && offB && argu(*offA, 0) == 0 && argu(*offB, 0) == 0 && calls_of((uint32_t)eA.ac, game::kHashForceAnim) == 0 && at<float>(mem(eB.e) + 0x68) == 0.0f,
			"after the update: set_pause(0) to each dummy once, no forced state / animation sent, m_nminhealth back");
		const int r2 = fk_react_body;
		call_h(game::kEnemyReact, eA.beh, dummy_args.data(), &bal);
		CHECK(fk_react_body == r2 + 1, "after practice: the enemy reacts again (gate closed; the patch stays until unload)");
		at<int32_t>(mem(gsc) + 0x24) = 3010; frame(1); // the Tutorial
		log_mark();
		tick("Practice mode: enemies stand still and take hits (experimental)");
		CHECK(log_has("Practice mode: refused (not in the Tutorial level"), "refused in the Tutorial level (logged)");
		draw("", "", true);
		CHECK(drew("[ ] Practice mode: enemies stand still and take hits (experimental)"), "the box is unticked again");
		at<int32_t>(mem(gsc) + 0x24) = 930; frame(1);
	}

	printf("  -- practice mode: an enemy the game had already paused stays paused when practice lets it go (build 9)\n");
	{
		AiE eP = mk_ai(33, 3, 6.0f, -3.0f);
		at<uint8_t>(eP.beh + game::kNode_Enabled) = 0; // a level script's set_pause(1) before practice
		const uint32_t keep_act2 = at<uint32_t>(mem(charlib) + 0x18);
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA.e, eP.e });
		log_mark();
		sbh_calls.clear();
		tick("Practice mode: enemies stand still and take hits (experimental)");
		Sleep(560); update(); frame(1);
		const SbhCall *onP = find_call((uint32_t)eP.handler, game::kHashSetPause);
		CHECK(onP && argu(*onP, 0) == 1 && at<float>(mem(eP.e) + 0x68) == 1.0f &&
			log_has("was already paused by the game; it stays paused when practice lets it go."),
			"build 9: an enemy the game had paused is still taken as a dummy (set_pause(1), m_nminhealth 1); that it was paused is logged");
		sbh_calls.clear();
		untick("Practice mode: enemies stand still and take hits (experimental)");
		update(); frame(1);
		const SbhCall *offA2 = find_call((uint32_t)eA.handler, game::kHashSetPause);
		CHECK(offA2 && argu(*offA2, 0) == 0 && calls_of((uint32_t)eP.handler, game::kHashSetPause) == 0 && at<uint8_t>(eP.beh + game::kNode_Enabled) == 0 &&
			at<uint8_t>(eA.beh + game::kNode_Enabled) == 1 && at<float>(mem(eP.e) + 0x68) == 0.0f,
			"build 9: practice off: set_pause(0) to the ordinary dummy, none to the one the game had paused (its root stays disabled), its own m_nminhealth back");
		at<uint32_t>(mem(charlib) + 0x18) = keep_act2;
		update(); frame(1);
	}

	printf("  -- practice mode: the game un-pauses a dummy it had paused; the release switches it back on (preview21, audit W-2)\n");
	{
		AiE eQ = mk_ai(33, 3, 7.0f, -3.0f);
		at<uint8_t>(eQ.beh + game::kNode_Enabled) = 0; // paused by a level script before practice
		const uint32_t keep_act3 = at<uint32_t>(mem(charlib) + 0x18);
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eQ.e });
		log_mark();
		tick("Practice mode: enemies stand still and take hits (experimental)");
		Sleep(560); update(); frame(1);
		CHECK(log_has("was already paused by the game; it stays paused when practice lets it go."), "preview21: the dummy starts as one the game had paused");
		at<uint8_t>(eQ.beh + game::kNode_Enabled) = 1; // the level script un-pauses it
		Sleep(2100); update(); frame(1);
		CHECK(log_has("Practice: the game switched ") && log_has("'s AI back on; paused again, and practice will un-pause it when it lets go."),
			"preview21 (W-2): the 2 s re-pause finds its AI on: the pause is the add-on's now (logged)");
		sbh_calls.clear();
		untick("Practice mode: enemies stand still and take hits (experimental)");
		update(); frame(1);
		const SbhCall *offQ = find_call((uint32_t)eQ.handler, game::kHashSetPause);
		CHECK(offQ && argu(*offQ, 0) == 0, "preview21 (W-2): practice off sends set_pause(0) to it (before: it stayed paused for the rest of the level)");
		at<uint32_t>(mem(charlib) + 0x18) = keep_act3;
		update(); frame(1);
	}

	printf("  -- dance: force_anim_always with the class's state id, paused like dummies, stop\n");
	{
		log_mark();
		draw("Dance!##ai", "", true); frame(1);
		draw("", "", true);
		CHECK(!log_has("Dance: on") && drew("(Dance!##ai) (disabled)") && drew("(Taunt (your hero)##ai) (disabled)"), "without the experimental box the buttons are greyed out");
		tick("Allow dance / taunt commands (experimental)");
		draw("Twilight taunt A (dominatrices, Twilight Lady)##aimv6", "", true); frame(1);
		sbh_calls.clear();
		draw("Dance!##ai", "", true); frame(1);
		CHECK(log_has("Dance: on, move Twilight taunt A (dominatrices, Twilight Lady) (state id 59), radius 15 m."), "dance on (logged)");
		update(); frame(1);
		const SbhCall *fa = find_call((uint32_t)eA.ac, game::kHashForceAnim), *fb = find_call((uint32_t)eB.ac, game::kHashForceAnim);
		CHECK(fa && argu(*fa, 0) == 59 && fa->a[1] == -1.0f && fa->a[2] == -1.0f, "class 10 enemy: force_anim_always(59, -1, -1) on its AnimationCtrl");
		CHECK(fb && argu(*fb, 0) == 70, "class 3 enemy (no Twilight taunt): Beckon (70) instead");
		CHECK(calls_of((uint32_t)eA.handler, game::kHashSetPause) == 1 && index_of((uint32_t)eA.handler, game::kHashSetPause) < index_of((uint32_t)eA.ac, game::kHashForceAnim),
			"dancers are paused first (set_pause before the animation)");
		CHECK(calls_of((uint32_t)eT.ac, game::kHashForceAnim) == 0 && calls_of((uint32_t)eU.ac, game::kHashForceAnim) == 0 && calls_of((uint32_t)eS.ac, game::kHashForceAnim) == 0,
			"the boss, the other root behaviour and the scripted enemy do not dance");
		draw("", "", true);
		CHECK(drew("Dancing: 2 enemies, move Twilight taunt A"), "panel: 2 dancers");
		sbh_calls.clear();
		Sleep(300); update(); frame(1);
		CHECK(calls_of((uint32_t)eA.ac, game::kHashForceAnim) == 1, "0.25 s later the move is forced again while the dancer plays something else (state id unreadable here)");
		at<int32_t>(mem(at<uint32_t>(mem(eA.e) + 0x28)) + 4) = 2; // ragdoll
		sbh_calls.clear();
		Sleep(300); update(); frame(1);
		CHECK(calls_of((uint32_t)eA.ac, game::kHashForceAnim) == 0, "not while the dancer is in a ragdoll (physics state 2)");
		at<int32_t>(mem(at<uint32_t>(mem(eA.e) + 0x28)) + 4) = 0;
		sbh_calls.clear();
		log_mark();
		draw("Stop dancing##ai", "", true); frame(1);
		update(); frame(1);
		const SbhCall *ia = find_call((uint32_t)eA.ac, game::kHashForceAnim), *pa = find_call((uint32_t)eA.handler, game::kHashSetPause);
		CHECK(ia && argu(*ia, 0) == 9 && pa && argu(*pa, 0) == 0 && index_of((uint32_t)eA.ac, game::kHashForceAnim) < index_of((uint32_t)eA.handler, game::kHashSetPause) &&
			log_has("Dance: 2 enemies stopped"), "stop: back to the combat idle (9), then set_pause(0) (logged)");
		sbh_calls.clear();
		draw("Taunt (your hero)##ai", "", true); frame(1); update(); frame(1);
		const SbhCall *ta = find_call((uint32_t)ac_r, game::kHashForceAnim);
		CHECK(ta && argu(*ta, 0) == 70 && log_has("Taunt: force_anim_always(70) on your hero sent."), "taunt: Beckon (70) on Rorschach's AnimationCtrl");
		// 0.2.0-preview23: a cage dance without the dance data in the running level: dominatrices beckon (no state 64 is ever sent)
		{
			draw("Cage dance C, 88 s (dominatrices; Bordello data with the dances)##aimv11", "", true); frame(1);
			draw("", "", true);
			CHECK(drew("Cage dances: not in this level's data"), "preview23: panel: the cage dances are not in this level's data");
			sbh_calls.clear();
			log_mark();
			draw("Dance!##ai", "", true); frame(1); update(); frame(1);
			const SbhCall *fc = find_call((uint32_t)eA.ac, game::kHashForceAnim);
			CHECK(fc && argu(*fc, 0) == 70 && log_has("Cage dances: not in this level's data (the variant test 5 Bordello data has them); dominatrices beckon instead."),
				"preview23: cage dance C chosen without the dance data: the class 10 enemy beckons (70), logged");
			draw("Stop dancing##ai", "", true); frame(1); update(); frame(1);
			// with the dance data: a manifest that says dance_states=64,65,66 and a Bordello header open from the add-on's pair
			draw("", "", true);
			const bool bord_on = drew((std::string("[x] ") + kBordello).c_str());
			const int32_t mode0 = at<int32_t>(mem(projlib) + 0xAC);
			at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1); // the Bordello box switches the data source only at the main menu
			untick(kBordello);
			CHECK(use_fixture("d3_dances"), "preview23: fixture d3_dances in place");
			log_mark();
			tick(kBordello);
			bool cok = false;
			const char *ph = (const char *)call_ctor(kHeaderName, 0x21, cok);
			// the session's manifest was read when the files first validated (earlier, from d3_valid): run d3_dances' text through the parser
			auto set_mf = (int (*)(const char *))GetProcAddress(addon, "wm_test_d3_manifest");
			const std::vector<uint8_t> mft = read_file("watchmen_menu_data\\manifest.txt");
			const std::string mfs(mft.begin(), mft.end());
			CHECK(set_mf && mfs.find("dance_states=64,65,66") != std::string::npos && set_mf(mfs.c_str()) == 1,
				"preview23: d3_dances' manifest (dance_states=64,65,66) goes through the loader's parser");
			at<int32_t>(mem(projlib) + 0xAC) = mode0; frame(1); update(); frame(1);
			draw("", "", true);
			CHECK(ph && ph != kHeaderName && drew("Cage dances: available"), "preview23: data with dance_states=64,65,66 and a header open from it: cage dances available");
			sbh_calls.clear();
			log_mark();
			draw("Dance!##ai", "", true); frame(1); update(); frame(1);
			const SbhCall *fd = find_call((uint32_t)eA.ac, game::kHashForceAnim), *fe2 = find_call((uint32_t)eB.ac, game::kHashForceAnim);
			CHECK(fd && argu(*fd, 0) == 64 && fe2 && argu(*fe2, 0) == 70 && log_has("Cage dances (states 64 .. 66): in this level's data."),
				"preview23: with the dance data the dominatrix gets force_anim_always(64), the class 3 enemy beckons (logged)");
			draw("Stop dancing##ai", "", true); frame(1); update(); frame(1);
			// 0.2.0-preview25: the random choices with the data (d3_dances also says fidget_states=90-115)
			{
				auto is_fidget = [](int32_t id) { return id >= 90 && id <= 115; };
				auto cnt = (long (*)(const char *))GetProcAddress(addon, "wm_test_counter");
				draw("", "", true);
				CHECK(drew("Idle / fidget moves: available"), "preview25: panel: idle / fidget moves available with fidget_states=90-115");
				draw("Random idle / fidget, a new one each time (per enemy; Bordello data with the fidgets)##aimv3", "", true); frame(1);
				sbh_calls.clear();
				log_mark();
				const long rp0 = cnt ? cnt("ai_repicks") : -1;
				draw("Dance!##ai", "", true); frame(1); update(); frame(1);
				const SbhCall *r1 = find_call((uint32_t)eA.ac, game::kHashForceAnim), *r3 = find_call((uint32_t)eB.ac, game::kHashForceAnim);
				const int32_t p1 = r1 ? (int32_t)argu(*r1, 0) : -1;
				CHECK(is_fidget(p1) && r3 && argu(*r3, 0) == 9 && log_has("Dance: random picks per enemy, a new one each time a move ends; idle / fidget states 90 .. 115 in this level's data."),
					"preview25: Random idle / fidget: the dominatrix gets one of 90 .. 115 (%d), the class 3 enemy the fighting stance (logged)", (int)p1);
				// the dominatrix's animation page: its state plays the pick, then ends (back to the combat idle 9)
				const uintptr_t ti = at<uint32_t>(game::kPageListTI), ti2 = heap(0x40);
				at<int32_t>(ti2 + 0x30) = 1;
				at<uint32_t>(game::kPageListTI) = (uint32_t)ti2;
				const uintptr_t est = make_entity(cls_other, 0x40), pg = heap(0x40), pe = heap(16), bb = heap(16), b0 = heap(16);
				at<uint32_t>(pg + game::kPage_State) = (uint32_t)est; at<uint32_t>(pe + 4) = (uint32_t)pg;
				at<uint32_t>(bb) = (uint32_t)make_list({ pe }); at<uint32_t>(b0 + 4) = (uint32_t)bb;
				const uint32_t keep_bl = at<uint32_t>(mem(eA.ac) + game::kAM_BankList);
				at<uint32_t>(mem(eA.ac) + game::kAM_BankList) = (uint32_t)make_list({ b0 });
				at<int32_t>(mem(est) + game::kAS_StateId) = p1;
				sbh_calls.clear();
				Sleep(300); update(); frame(1); Sleep(300); update(); frame(1);
				CHECK(calls_of((uint32_t)eA.ac, game::kHashForceAnim) == 0, "preview25: while it plays the pick: nothing sent, no new pick");
				at<int32_t>(mem(est) + game::kAS_StateId) = 9; // the move stepped out at 90 %
				sbh_calls.clear();
				Sleep(300); update(); frame(1);
				const SbhCall *r2 = find_call((uint32_t)eA.ac, game::kHashForceAnim);
				const int32_t p2 = r2 ? (int32_t)argu(*r2, 0) : -1;
				CHECK(is_fidget(p2) && p2 != p1 && cnt && cnt("ai_repicks") - rp0 >= 3,
					"preview25: the move ended: a new pick (%d after %d), never the same twice; picks counted", (int)p2, (int)p1);
				draw("Stop dancing##ai", "", true); frame(1); update(); frame(1);
				draw("Random cage dance, a new one each time (per enemy; Bordello data with the dances)##aimv2", "", true); frame(1);
				sbh_calls.clear();
				draw("Dance!##ai", "", true); frame(1); update(); frame(1);
				const SbhCall *r4 = find_call((uint32_t)eA.ac, game::kHashForceAnim), *r5 = find_call((uint32_t)eB.ac, game::kHashForceAnim);
				CHECK(r4 && (argu(*r4, 0) >= 64 && argu(*r4, 0) <= 66) && r5 && argu(*r5, 0) == 70, "preview25: Random cage dance: 64 .. 66 for the dominatrix, Beckon for class 3");
				draw("Stop dancing##ai", "", true); frame(1); update(); frame(1);
				at<uint32_t>(mem(eA.ac) + game::kAM_BankList) = keep_bl;
				at<uint32_t>(game::kPageListTI) = (uint32_t)ti;
			}
			at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1);
			untick(kBordello);
			CHECK(use_fixture(have_real ? "d3_real" : "d3_valid"), "preview23: the previous fixture back");
			if (set_mf)
				set_mf("format=wm-d3-manifest-1\nh.size=1\ns.size=1\n"); // no dance_states again
			if (bord_on)
				tick(kBordello);
			at<int32_t>(mem(projlib) + 0xAC) = mode0; frame(1);
			// 0.2.0-preview25: Random idle / fidget without the data: the fighting stance for the dominatrix
			{
				draw("Random idle / fidget, a new one each time (per enemy; Bordello data with the fidgets)##aimv3", "", true); frame(1);
				sbh_calls.clear();
				log_mark();
				draw("Dance!##ai", "", true); frame(1); update(); frame(1);
				const SbhCall *r6 = find_call((uint32_t)eA.ac, game::kHashForceAnim);
				CHECK(r6 && argu(*r6, 0) == 9 && log_has("idle / fidget states 90 .. 115 not in this level's data (the fighting stance or Beckon instead)."),
					"preview25: without the data Random idle / fidget gives the dominatrix the fighting stance (logged)");
				draw("Stop dancing##ai", "", true); frame(1); update(); frame(1);
			}
			draw("Twilight taunt A (dominatrices, Twilight Lady)##aimv6", "", true); frame(1);
		}
		untick("Allow dance / taunt commands (experimental)");
	}

	printf("  -- clear the room: StructType_New, give_damage {0, struct} with 100000, StructType_Destroy; kept, protected, busy, far\n");
	{
		std::vector<AiStructLog> slog;
		fk_ai_slog = &slog;
		at<uint32_t>(game::kDamageStructType) = (uint32_t)heap(0x40); // the CharacterDamageStruct type object
		g_ai_gd.clear();
		AiE kA = mk_ai(33, 10, 6.0f, 0.0f), kKept = mk_ai(33, 10, 7.0f, 0.0f), kProt = mk_ai(33, 10, 8.0f, 0.0f), kBusy = mk_ai(33, 3, 9.0f, 0.0f),
			kFar = mk_ai(33, 3, 200.0f, 0.0f);
		at<float>(mem(kKept.e) + 0x68) = 1.0f;
		at<int32_t>(mem(kProt.e) + 0x6C) = 1;
		at<uint32_t>(mem(kBusy.ac) + game::kACW_SlaveOf) = (uint32_t)ror; // a paired move
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, kA.e, kKept.e, kProt.e, kBusy.e, kFar.e, eT.e });
		log_mark();
		draw("Knock out enemies near me##ai", "", true);
		draw("", "", true);
		CHECK(!drew("modal 'Knock out enemies?'") && drew("(Knock out enemies near me##ai) (disabled)"), "without the experimental box the button is greyed out");
		tick("Allow clearing the room (experimental)");
		draw("Knock out enemies near me##ai", "", true);
		draw("", "", true);
		CHECK(drew("modal 'Knock out enemies?'"), "the button opens the confirmation (Cancel first)");
		draw("Knock out", "", true); frame(1);
		CHECK(slog.empty() && g_ai_gd.empty(), "nothing before the update");
		update(); frame(1);
		CHECK(slog.size() == 2 && slog[0].kind == 1 && slog[1].kind == 2 && slog[0].handle == slog[1].handle && slog[0].type == at<uint32_t>(game::kDamageStructType) &&
			g_ai_gd.size() == 1 && g_ai_gd[0].self == (uint32_t)kA.e && g_ai_gd[0].handle == slog[0].handle && g_ai_gd[0].damage == 100000.0f && g_ai_gd[0].inflictor == 0,
			"one enemy: New -> give_damage(args[1] = the struct, damage 100000, no inflictor) -> Destroy of the same struct");
		CHECK(hp(kA.e) == 0.0f && hp(kKept.e) == 100.0f && hp(kProt.e) == 100.0f && hp(kBusy.e) == 100.0f && hp(kFar.e) == 100.0f && hp(eT.e) == 100.0f && hp(ror) == 60.0f,
			"only that enemy died: kept-alive, protected, busy, far, the boss and the heroes untouched");
		Sleep(3100); update(); frame(1);
		CHECK(log_has("Clear room: 1 knocked out, 1 kept alive by the level (min health), 1 protected, 1 skipped (in a move), 1 out of range, radius 30 m.") && g_ai_gd.size() == 1,
			"the enemy in a paired move was retried for 3 s, then reported (logged)");
		tick("Whole level (every active enemy)##ai");
		at<uint32_t>(mem(kBusy.ac) + game::kACW_SlaveOf) = 0;
		draw("Knock out enemies near me##ai", "", true); draw("Knock out", "", true); frame(1);
		update(); frame(1);
		CHECK(g_ai_gd.size() == 3 && hp(kBusy.e) == 0.0f && hp(kFar.e) == 0.0f && log_has("2 knocked out") && log_has(", whole level."), "whole level: the far one too");
		untick("Whole level (every active enemy)##ai");
		untick("Allow clearing the room (experimental)");
		fk_ai_slog = nullptr;
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA.e, eB.e, eS.e, eT.e, eU.e });
	}

	printf("  -- reset fight: the existing 'Restart at last checkpoint' path\n");
	{
		log_mark();
		at<uint32_t>(mscm + 0) = (uint32_t)sc8; // a load is pending: the checkpoint path refuses (nothing reloads in this test)
		draw("Reset fight (reload the last checkpoint)##ai", "", true); draw("Reload", "", true); frame(2);
		CHECK(log_has("Reset fight: respawning an encounter is not possible in this game; reloading the last checkpoint instead.") && log_has("Checkpoint select: refused ("),
			"confirmed: logged, then the checkpoint restart with its own refusals");
		at<uint32_t>(mscm + 0) = 0; frame(1);
	}

	printf("  -- hero speed: AnimationCtrlWM +0x10C x factor, partner box, face class, restore\n");
	{
		log_mark();
		set_slider("Hero speed##ai", 1.25f);
		tick("Change hero speed (not game speed)##ai");
		frame(1);
		CHECK(at<float>(mem(ac_r) + game::kACW_CharSpeed) == 1.25f && at<float>(mem(ac_n) + game::kACW_CharSpeed) == 1.0f &&
			log_has("Hero speed 1.25x (Rorschach AnimationCtrl 0x"), "Rorschach 1.25 (logged); the AI partner untouched");
		tick("Also the AI partner##aisp");
		frame(1);
		CHECK(at<float>(mem(ac_n) + game::kACW_CharSpeed) == 1.25f, "partner box: Nite Owl 1.25 too");
		untick("Also the AI partner##aisp");
		frame(1);
		CHECK(at<float>(mem(ac_n) + game::kACW_CharSpeed) == 1.0f, "partner box off: Nite Owl back to 1.0");
		at<int32_t>(mem(ac_n) + game::kACW_ClassId) = 7;
		tick("Also the AI partner##aisp");
		frame(1);
		CHECK(at<float>(mem(ac_n) + game::kACW_CharSpeed) == 1.0f, "a face class (7) is never written");
		untick("Also the AI partner##aisp");
		at<int32_t>(mem(ac_n) + game::kACW_ClassId) = 1;
		draw("1.5x##aisp", "", true); frame(1);
		CHECK(at<float>(mem(ac_r) + game::kACW_CharSpeed) == 1.5f, "preset 1.5x");
		at<float>(mem(ac_r) + game::kACW_CharSpeed) = 1.0f; frame(1);
		CHECK(at<float>(mem(ac_r) + game::kACW_CharSpeed) == 1.5f, "kept every frame");
		untick("Change hero speed (not game speed)##ai");
		CHECK(at<float>(mem(ac_r) + game::kACW_CharSpeed) == 1.0f && log_has("Hero speed off (box unticked): 1 hero(es) back to their own speed."), "untick: 1.0 back (logged)");
		set_slider("Hero speed##ai", 1.25f); draw("", "", true);
	}

	printf("  -- build 11: park the AI partner (the game's AI pause), partner never attacks (the never-attack gates)\n");
	{
		const uintptr_t hN = make_entity(cls_other, 0x40), behN = make_entity(cls_beh, 0x80);
		at<uint32_t>(mem(behN) + 0x00) = (uint32_t)nite;
		at<uint32_t>(mem(hN) + game::kBH_ActiveRoot) = (uint32_t)behN;
		at<uint8_t>(behN + game::kNode_Enabled) = 1;
		const uint32_t keep_h = at<uint32_t>(mem(nite) + 0x08);
		at<uint32_t>(mem(nite) + 0x08) = (uint32_t)hN;
		at<float>(mem(nite) + game::kCR_MoveHeading) = 0.25f; at<float>(mem(nite) + game::kCR_FaceHeading) = 0.75f;
		log_mark();
		sbh_calls.clear();
		tick("Park the partner: he stands still (experimental)");
		CHECK(sbh_calls.empty(), "park ticked: nothing is sent from 'present'");
		update(); frame(1);
		const SbhCall *mv = find_call((uint32_t)nite, game::kHashSetMovement), *ps = find_call((uint32_t)hN, game::kHashSetPause);
		CHECK(mv && ps && mv->a[0] == 0.25f && mv->a[1] == 0.75f && mv->a[2] == 0.0f && argu(*ps, 0) == 1 && calls_of((uint32_t)ror, game::kHashSetMovement) == 0 &&
			log_has("Park the partner: ") && log_has(" paused where he stands (the game's AI pause)."),
			"after the update: Nite Owl set_movement(his headings, speed 0) and set_pause(1) on his behaviour handler; Rorschach untouched; logged");
		at<uint8_t>(behN + game::kNode_Enabled) = 0; // what set_pause(1) does in the game
		Sleep(1100); update(); frame(1);
		CHECK(calls_of((uint32_t)hN, game::kHashSetPause) == 1, "still paused a second later: nothing sent again");
		at<uint8_t>(behN + game::kNode_Enabled) = 1; // the game switched him back on
		log_mark();
		Sleep(1100); update(); frame(1);
		CHECK(calls_of((uint32_t)hN, game::kHashSetPause) == 2 && log_has("Park the partner: the game switched his AI back on; paused again (1 time(s))."),
			"the game switched his AI on again: paused again within a second (logged)");
		draw("", "", true);
		CHECK(drew("    parked (the game's AI pause); the game switched his AI back on 1 time(s) (paused again each time)"), "the panel line");
		log_mark();
		untick("Park the partner: he stands still (experimental)"); update(); frame(1);
		const SbhCall *last = nullptr;
		for (const SbhCall &c : sbh_calls) if (c.self == (uint32_t)hN && c.hash == game::kHashSetPause) last = &c;
		CHECK(last && argu(*last, 0) == 0 && log_has("Park the partner: released, his AI is on again (paused again 1 time(s) while parked)."),
			"untick: set_pause(0) after the next update (logged)");
		// 0.2.0-preview15 (review MAJOR-1): parked while the game had paused him itself, then the game switched him on and the add-on
		// paused him again: the release must switch him on (before: 'he stays as the game left him' = paused for the level)
		at<uint8_t>(behN + game::kNode_Enabled) = 0; // the game's own pause
		tick("Park the partner: he stands still (experimental)");
		log_mark();
		update(); frame(1);
		CHECK(log_has("; the game had already paused him."), "parked while the game had him paused (logged)");
		at<uint8_t>(behN + game::kNode_Enabled) = 1; // the game un-pauses him
		Sleep(1100); update(); frame(1);
		CHECK(log_has("Park the partner: the game switched his AI back on; paused again (1 time(s))."), "the game switched him on: paused again by the add-on");
		at<uint8_t>(behN + game::kNode_Enabled) = 0;
		sbh_calls.clear();
		log_mark();
		untick("Park the partner: he stands still (experimental)"); update(); frame(1);
		last = nullptr;
		for (const SbhCall &c : sbh_calls) if (c.self == (uint32_t)hN && c.hash == game::kHashSetPause) last = &c;
		CHECK(last && argu(*last, 0) == 0 && log_has("Park the partner: released, his AI is on again (paused again 1 time(s) while parked)."),
			"build 15 (MAJOR-1): the pause was the add-on's at the end, so untick sends set_pause(0) (logged 'his AI is on again')");
		// partner never attacks: the four gates (installed by the earlier tests) refuse only the AI partner's attack starts
		uint32_t dn[2] = { (uint32_t)nite, (uint32_t)behN }, de[2] = { (uint32_t)eA.e, (uint32_t)eA.beh };
		const uintptr_t orchN = make_entity(cls_other, 0x40);
		int d0 = fk_na_d;
		bool b1 = false, b2 = false;
		call_h(game::kReqAttack, orchN, dn, &b1);
		CHECK(fk_na_d == d0 + 1 && b1, "box off: Nite Owl's attack request runs the game's body");
		tick("Partner never attacks (experimental)");
		d0 = fk_na_d;
		call_h(game::kReqAttack, orchN, dn, &b1);
		call_h(game::kReqAttack, orchN, de, &b2);
		draw("", "", true);
		CHECK(fk_na_d == d0 + 1 && b1 && b2 && drew("    his attack starts refused: 1, let through (forced by the game or a paired move): 0 (never-attack gates installed)"),
			"ticked: Nite Owl's request refused (counted, panel), the enemy's request runs (mood default)");
		// 0.2.0-preview15 (review MINOR-10): his forced ExecuteAttack (tForceAllow) and his attacks inside a paired move go through
		{
			const uintptr_t lN = make_entity(cls_other, 0x80);
			at<uint32_t>(mem(lN) + game::kCRL_CharacterRoot) = (uint32_t)nite;
			uint32_t x0[2] = { 1, 0 }, x1[2] = { 1, 1 };
			bool bx = false;
			int c0 = fk_na_c;
			call_h(game::kExecuteAttack, lN, x0, &bx);
			const bool refused = fk_na_c == c0 && bx;
			c0 = fk_na_c;
			call_h(game::kExecuteAttack, lN, x1, &bx);
			const bool forced = fk_na_c == c0 + 1 && bx;
			at<int32_t>(mem(phys_n) + game::kCP_State) = 3; // a paired move (absolute animation)
			d0 = fk_na_d;
			call_h(game::kReqAttack, orchN, dn, &b1);
			const bool paired = fk_na_d == d0 + 1 && b1;
			at<int32_t>(mem(phys_n) + game::kCP_State) = 0;
			draw("", "", true);
			CHECK(refused && forced && paired && drew("    his attack starts refused: 2, let through (forced by the game or a paired move): 2 (never-attack gates installed)"),
				"build 15: ExecuteAttack(1, tForceAllow 0) refused, (1, 1) runs the game's body; a request in physics state 3 runs; panel counts 2 / 2");
		}
		untick("Partner never attacks (experimental)");
		d0 = fk_na_d;
		call_h(game::kReqAttack, orchN, dn, &b1);
		CHECK(fk_na_d == d0 + 1, "unticked: his requests run again");
		at<uint32_t>(mem(nite) + 0x08) = keep_h;
	}

	printf("  -- swap heroes: PlayerManager.command_reset(0), the other control's command_activate_player_ctrl(0, 0, hero), +0x88, rollback\n");
	{
		const uintptr_t plib = make_entity(cls_other, 0x40), pm = make_entity(cls_other, 0x40), pctrl1 = make_entity(cls_other, 0x100);
		at<uint32_t>(mem(plib) + 0) = (uint32_t)pm; at<uint32_t>(0x00E171CC) = (uint32_t)plib;
		at<uint32_t>(mem(pm) + 0) = (uint32_t)make_list({ pctrl, pctrl1 });
		at<int32_t>(mem(pctrl) + game::kPC_PlayerId) = 0; at<int32_t>(mem(pctrl1) + game::kPC_PlayerId) = -1; at<int32_t>(mem(pctrl1) + 0x24) = 0;
		at<uint32_t>(mem(pctrl1) + 0x9C) = (uint32_t)make_list({});
		g_ai_ctrl[0] = pctrl; g_ai_ctrl[1] = pctrl1;
		const int32_t inv0 = at<int32_t>(mem(charlib) + 0x28);
		log_mark();
		draw("Play as Nite Owl##ai", "", true); frame(1);
		CHECK(!log_has("Swap:"), "without the experimental box the button is greyed out");
		tick("Allow swapping heroes (experimental)");
		at<int32_t>(mem(projlib) + 0xAC) = 3; frame(1);
		draw("Play as Nite Owl##ai", "", true); frame(1);
		CHECK(log_has("Swap: refused (co-op: both heroes are players already)."), "co-op refused");
		at<int32_t>(mem(projlib) + 0xAC) = 1; at<int32_t>(mem(pm) + game::kPM_PvpBegun) = 1; frame(1);
		draw("Play as Nite Owl##ai", "", true); frame(1);
		CHECK(log_has("Swap: refused (the versus fight has begun)."), "versus begun refused");
		at<int32_t>(mem(pm) + game::kPM_PvpBegun) = 0;
		set_pos(nite, 40.0f, 0.0f, 0.0f); frame(1);
		draw("Play as Nite Owl##ai", "", true); frame(1);
		CHECK(log_has("Swap: refused (bring your partner closer"), "partner 40 m away refused");
		set_pos(nite, 3.0f, 0.0f, 0.0f); frame(1);
		sbh_calls.clear();
		log_mark();
		draw("Play as Nite Owl##ai", "", true); frame(1);
		CHECK(sbh_calls.empty(), "requested; nothing sent from 'present'");
		update(); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1, "both heroes protected while the swap runs (the heroes-invulnerable flag)");
		CHECK(sbh_calls.size() >= 1 && sbh_calls[0].self == (uint32_t)pm && sbh_calls[0].hash == game::kHashPmReset && argu(sbh_calls[0], 0) == 0,
			"step 1: PlayerManager.command_reset(0)");
		update(); frame(1);
		const SbhCall *act = find_call((uint32_t)pctrl1, game::kHashActivateCtrl);
		CHECK(act && argu(*act, 0) == 0 && argu(*act, 1) == 0 && argu(*act, 2) == (uint32_t)nite && calls_of((uint32_t)pctrl, game::kHashActivateCtrl) == 0,
			"step 2: ctrl 1 (free: _iplayerid -1) gets command_activate_player_ctrl(0, 0, Nite Owl)");
		update(); frame(1);
		CHECK(at<uint32_t>(mem(nite) + 0x88) == (uint32_t)pctrl1 && at<uint32_t>(mem(ror) + 0x88) == 0 &&
			log_has("Swap: now playing Nite Owl (ctrl 1, SendByHash reset 1 activate 1); Rorschach is the AI partner."),
			"step 3: Nite Owl bound to ctrl 1, Rorschach's m_eplayerctrl cleared (nothing in the game clears it) (logged)");
		draw("", "", true);
		CHECK(drew("You are playing Nite Owl (swapped; your save stays Rorschach's).") && drew("(Play as Rorschach##ai)") && at<int32_t>(mem(charlib) + 0x28) == 1 &&
			at<int32_t>(mem(projlib) + 0xAC) == 1, "panel: swapped; protection on; game mode untouched");
		// 0.2.0-preview6 review fix: the protection is an override; the user's two boxes and the settings file are not changed
		CHECK(inv0 != 0 || (drew("[ ] Invulnerable heroes") && drew("On anyway while the heroes are swapped (swap protection); your box is kept as it is.")),
			"swapped: the 'Invulnerable heroes' box stays as the user set it (off) and says the protection holds it on");
		open_overlay(nullptr, true, 0); frame(1); open_overlay(nullptr, false, 0); frame(1); // closing the menu saves the settings file
		CHECK(inv0 != 0 || (ini_file_has("[cheats]\r\ninvuln=0\r\n") && ini_file_has("partner_invuln=0\r\n")),
			"swapped: the settings file keeps invuln=0 / partner_invuln=0 (a crash while swapped does not restore invulnerability)");
		sbh_calls.clear();
		log_mark();
		draw("Play as Rorschach##ai", "", true); frame(1);
		update(); frame(1); update(); frame(1); update(); frame(1);
		const SbhCall *back = find_call((uint32_t)pctrl, game::kHashActivateCtrl);
		CHECK(back && argu(*back, 2) == (uint32_t)ror && at<uint32_t>(mem(ror) + 0x88) == (uint32_t)pctrl && at<uint32_t>(mem(nite) + 0x88) == 0 &&
			log_has("Swap: back to Rorschach (ctrl 0"), "swap back: reset, ctrl 0 gets Rorschach, Nite Owl's +0x88 cleared (logged)");
		frame(2);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == inv0, "protection handed back: the heroes-invulnerable flag as it was (%d)", inv0);
		// rollback: the other control never accepts Nite Owl
		g_ai_act_refuse_hero = (uint32_t)nite;
		log_mark();
		draw("Play as Nite Owl##ai", "", true); frame(1);
		update(); frame(1); update(); frame(1);
		Sleep(1100); update(); frame(1);
		update(); frame(1); update(); frame(1); update(); frame(1);
		CHECK(log_has("Swap failed at step 2: the other player control did not become free / accept the hero within 1 s; original binding restored.") &&
			at<uint32_t>(mem(ror) + 0x88) == (uint32_t)pctrl && at<uint32_t>(mem(nite) + 0x88) == 0, "rollback after 1 s: Rorschach bound to ctrl 0 again (logged)");
		g_ai_act_refuse_hero = 0;
		// Switch everything off while swapped, the swap back refused at first (partner 40 m away): retried until it is done
		draw("Play as Nite Owl##ai", "", true); frame(1);
		update(); frame(1); update(); frame(1); update(); frame(1);
		CHECK(at<uint32_t>(mem(nite) + 0x88) == (uint32_t)pctrl1 && at<int32_t>(mem(charlib) + 0x28) == 1, "swapped again (Nite Owl on ctrl 1, protected)");
		set_pos(nite, 40.0f, 0.0f, 0.0f); frame(1);
		log_mark();
		draw("Switch everything off", "", true); frame(1);
		update(); frame(1); frame(1);
		CHECK(log_has("Swap back (Switch everything off): waiting (bring your partner closer") && at<uint32_t>(mem(nite) + 0x88) == (uint32_t)pctrl1 &&
			at<int32_t>(mem(charlib) + 0x28) == 1, "switched off with the partner 40 m away: the swap back waits (logged once), the heroes stay protected");
		draw("", "", true);
		CHECK(drew("Switch everything off: the swap back to Rorschach is pending; waiting: bring your partner closer") && drew("[ ] Allow swapping heroes (experimental)"),
			"a warning at the top of the window while the swap back is pending; the Allow box is off (the retry ignores it)");
		set_pos(nite, 3.0f, 0.0f, 0.0f); Sleep(600); frame(1);
		update(); frame(1); update(); frame(1); update(); frame(1); frame(2);
		CHECK(log_has("Swap back (Switch everything off): requested.") && log_has("Swap: back to Rorschach (ctrl 0") && log_has("Swap back (Switch everything off): done.") &&
			at<uint32_t>(mem(ror) + 0x88) == (uint32_t)pctrl && at<uint32_t>(mem(nite) + 0x88) == 0 && at<int32_t>(mem(charlib) + 0x28) == inv0,
			"partner close again: the retry swaps back to Rorschach, protection handed back (logged)");
		draw("", "", true);
		CHECK(!drew("the swap back to Rorschach is pending"), "the warning is gone");
		tick("Allow swapping heroes (experimental)");
		untick("Allow swapping heroes (experimental)");
		at<uint32_t>(0x00E171CC) = keep_plib;
		g_ai_ctrl[0] = g_ai_ctrl[1] = 0;
	}

	printf("  -- hero weapons: the disarm event's sends for Rorschach, never breaks, Nite Owl refused\n");
	{
		const uintptr_t W = make_entity(cls_wpn, 0x40);
		at<float>(mem(W) + game::kWB_Durability) = 0.5f;
		at<uint32_t>(W + 0x20) = (uint32_t)cstr_dup("PoliceBaton");
		AiE eW = mk_ai(33, 10, 2.0f, 1.0f);
		at<uint32_t>(mem(eW.e) + game::kCR_Weapon) = (uint32_t)W;
		at<uint32_t>(eW.e + 0x20) = (uint32_t)cstr_dup("Dominatrix_07");
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eW.e, eT.e });
		tick("Allow hero weapons (experimental)");
		{ // build 8 (review B11): the game refuses the pickup: the hero's weapon pointer is not written
			const uintptr_t W2 = make_entity(cls_wpn, 0x40);
			at<uint32_t>(W2 + 0x20) = (uint32_t)cstr_dup("Crowbar");
			AiE eW2 = mk_ai(33, 10, 1.5f, 1.0f);
			at<uint32_t>(mem(eW2.e) + game::kCR_Weapon) = (uint32_t)W2;
			at<uint32_t>(eW2.e + 0x20) = (uint32_t)cstr_dup("Dominatrix_08");
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eW2.e, eW.e, eT.e });
			g_ai_pickup_refuse = true;
			log_mark();
			draw("Take the nearest enemy's weapon##ai", "", true); frame(1); update(); frame(1);
			g_ai_pickup_refuse = false;
			CHECK(at<uint32_t>(mem(ror) + game::kCR_Weapon) == 0 && log_has("Weapon: refused (the game refused the pickup of Crowbar)."),
				"build 8 (B11): do_actual_pickup answered 0: Rorschach +0xD4 is NOT written (still empty), refusal logged");
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eW.e, eT.e });
		}
		sbh_calls.clear();
		log_mark();
		draw("Take the nearest enemy's weapon##ai", "", true); frame(1);
		update(); frame(1);
		const int i1 = index_of((uint32_t)eW.e, game::kHashForceDropWeapon), i2 = index_of((uint32_t)W, game::kHashDoActualPickup);
		const SbhCall *pk = find_call((uint32_t)W, game::kHashDoActualPickup);
		CHECK(i1 >= 0 && i2 > i1 && pk && argu(*pk, 0) == (uint32_t)ror && pk->a[1] == 0.1f && at<uint32_t>(mem(ror) + game::kCR_Weapon) == (uint32_t)W &&
			at<uint32_t>(mem(eW.e) + game::kCR_Weapon) == 0 && log_has("Weapon: Rorschach took PoliceBaton from Dominatrix_07 (SendByHash drop 1 pickup 1)."),
			"take: the enemy's force_drop_weapon, then the weapon's do_actual_pickup(Rorschach, 0.1), Rorschach +0xD4 = the weapon (logged)");
		tick("My weapon never breaks##ai");
		CHECK(at<float>(mem(W) + game::kWB_Durability) == 1.0f, "never breaks: durability 0.5 -> 1.0");
		sbh_calls.clear();
		draw("Drop my weapon##ai", "", true); frame(1); update(); frame(1);
		CHECK(calls_of((uint32_t)ror, game::kHashForceDropWeapon) == 1 && at<uint32_t>(mem(ror) + game::kCR_Weapon) == 0 && log_has("Weapon: Rorschach dropped his weapon"),
			"drop: Rorschach's own force_drop_weapon (logged)");
		// 0.2.0-preview26 (TODO 1r): spawn: the weapons the enemies' def collections hold; the game arms the nearest carrier, Rorschach takes it
		{
			const uintptr_t de = at<uint32_t>(mem(eW.e) + game::kCR_Def);
			const uint32_t keep1 = at<uint32_t>(mem(de) + game::kDef_WeaponOneHand), keep2 = at<uint32_t>(mem(de) + game::kDef_WeaponTwoHands);
			auto tmpl = [&](const char *nm, int32_t id) { const uintptr_t t = make_entity(cls_wpn, 0x40); at<uint32_t>(t + 0x20) = (uint32_t)cstr_dup(nm);
				at<int32_t>(mem(t) + game::kWB_ModelId) = id; return t; };
			const uintptr_t T1 = tmpl("Bat", 7), T2 = tmpl("Pipe", 9), T3 = tmpl("Sledgehammer", 4);
			const uintptr_t c1 = make_entity(cls_other, 0x40), c2 = make_entity(cls_other, 0x40);
			at<uint32_t>(mem(c1)) = (uint32_t)make_list({ T1, T2 }); at<uint32_t>(mem(c2)) = (uint32_t)make_list({ T3 });
			at<uint32_t>(mem(de) + game::kDef_WeaponOneHand) = (uint32_t)c1; at<uint32_t>(mem(de) + game::kDef_WeaponTwoHands) = (uint32_t)c2;
			at<int32_t>(mem(eW.e) + game::kCR_PriorityWeaponModel) = 0; at<int32_t>(mem(eW.e) + game::kCR_WeaponType) = -1;
			Sleep(1100); frame(1);
			draw("", "", true);
			CHECK(drew("Bat (one hand)") && drew("Pipe (one hand)##aiwc1") && drew("Sledgehammer (two hands)##aiwc2") && drew("Spawn it in my hands##ai"),
				"preview26: the spawn list: the enemies' def weapon collections, one hand and two hands, each template once");
			draw("Pipe (one hand)##aiwc1", "", true); frame(1);
			const uintptr_t NW = make_entity(cls_wpn, 0x40);
			at<uint32_t>(NW + 0x20) = (uint32_t)cstr_dup("Pipe");
			g_ai_sw_new = (uint32_t)NW;
			sbh_calls.clear();
			log_mark();
			draw("Spawn it in my hands##ai", "", true); frame(1); update(); frame(1);
			g_ai_sw_new = 0;
			const int is = index_of((uint32_t)eW.e, game::kHashSetWeapon), idr = index_of((uint32_t)eW.e, game::kHashForceDropWeapon),
				ip = index_of((uint32_t)NW, game::kHashDoActualPickup);
			CHECK(is >= 0 && idr > is && ip > idr && g_ai_sw_type == 0 && g_ai_sw_prio == 9 && at<int32_t>(mem(eW.e) + game::kCR_PriorityWeaponModel) == 0 &&
				at<uint32_t>(mem(ror) + game::kCR_Weapon) == (uint32_t)NW && at<uint32_t>(mem(eW.e) + game::kCR_Weapon) == 0 &&
				at<int32_t>(mem(eW.e) + game::kCR_WeaponType) == -1 &&
				log_has("Weapon: new Pipe made on Dominatrix_07 (command_set_weapon 1, model id 9, one hand) and taken (drop 1 pickup 1)."),
				"preview26: spawn Pipe: command_set_weapon(0) to the nearest carrier with priority model 9 (put back to 0 after), then the take "
				"steps; Rorschach holds the new weapon, the carrier is unarmed with its weapon type back (-1) (logged)");
			draw("Drop my weapon##ai", "", true); frame(1); update(); frame(1);
			// the game gives no weapon (it waits for something): refused, nothing written
			draw("Sledgehammer (two hands)##aiwc2", "", true); frame(1);
			log_mark();
			draw("Spawn it in my hands##ai", "", true); frame(1); update(); frame(1);
			CHECK(g_ai_sw_type == 1 && at<uint32_t>(mem(ror) + game::kCR_Weapon) == 0 && at<int32_t>(mem(eW.e) + game::kCR_WeaponType) == -1 &&
				log_has("Weapon: refused (command_set_weapon gave Dominatrix_07 no weapon (handled 1))."),
				"preview26: two hands, and the game gives no weapon: refused with the reason, the carrier's type put back");
			// the carrier's weapon type goes back on every exit after command_set_weapon that leaves the carrier unarmed
			{
				const uintptr_t NW2 = make_entity(cls_wpn, 0x40);
				at<uint32_t>(NW2 + 0x20) = (uint32_t)cstr_dup("Sledgehammer");
				g_ai_sw_new = (uint32_t)NW2;
				g_ai_pickup_refuse = true;
				log_mark();
				draw("Spawn it in my hands##ai", "", true); frame(1); update(); frame(1);
				g_ai_pickup_refuse = false;
				CHECK(g_ai_sw_type == 1 && at<uint32_t>(mem(ror) + game::kCR_Weapon) == 0 && at<uint32_t>(mem(eW.e) + game::kCR_Weapon) == 0 &&
					at<int32_t>(mem(eW.e) + game::kCR_WeaponType) == -1 && log_has("Weapon: refused (the game refused the pickup of Sledgehammer)."),
					"spawn, the game refuses the pickup: refused with the reason, Rorschach unarmed, the unarmed carrier's type put back (-1, not 1)");
				const uintptr_t NW3 = make_entity(cls_wpn, 0x40);
				at<uint32_t>(NW3 + 0x20) = (uint32_t)cstr_dup("Sledgehammer");
				g_ai_sw_new = (uint32_t)NW3;
				g_ai_drop_empty = true;
				log_mark();
				draw("Spawn it in my hands##ai", "", true); frame(1); update(); frame(1);
				g_ai_drop_empty = false;
				g_ai_sw_new = 0;
				CHECK(g_ai_sw_type == 1 && at<uint32_t>(mem(ror) + game::kCR_Weapon) == 0 && at<uint32_t>(mem(eW.e) + game::kCR_Weapon) == 0 &&
					at<int32_t>(mem(eW.e) + game::kCR_WeaponType) == -1 && log_has("Weapon: refused (that enemy has no weapon)."),
					"spawn, the carrier's drop hands back no weapon: refused with the reason, the unarmed carrier's type put back (-1, not 1)");
			}
			at<uint32_t>(mem(de) + game::kDef_WeaponOneHand) = keep1; at<uint32_t>(mem(de) + game::kDef_WeaponTwoHands) = keep2;
			Sleep(1100); frame(1);
			draw("", "", true);
			CHECK(!drew("Spawn it in my hands##ai") && drew("Spawn a weapon: no living enemy here carries one"), "preview26: no collections: no list, the reason shown");
		}
		at<int32_t>(mem(ror) + 0) = 1; frame(1);
		log_mark();
		draw("Take the nearest enemy's weapon##ai", "", true); frame(1);
		CHECK(log_has("Weapon: refused (Nite Owl has no weapon moves in this game)."), "Nite Owl as the player: refused with the reason");
		at<int32_t>(mem(ror) + 0) = 0; frame(1);
		untick("My weapon never breaks##ai");
		untick("Allow hero weapons (experimental)");
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite, eA.e, eB.e, eS.e, eT.e, eU.e });
	}

	printf("  -- camera scenes: _tskipable on the tour that holds the player, restored after it / on untick\n");
	{
		const uintptr_t tour = make_entity(cls_tour, 0x80), other_key = make_entity(cls_other, 0x80), cam = make_entity(cls_other, 0x40);
		at<uint32_t>(cam + 0x20) = (uint32_t)cstr_dup("LadderCam01");
		at<uint32_t>(mem(tour) + game::kTAC_Camera) = (uint32_t)cam;
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ tour, other_key });
		log_mark();
		tick("Let me skip every camera scene (experimental)");
		CHECK(at<int32_t>(mem(tour) + game::kTAC_Skipable) == 1 && at<int32_t>(mem(other_key) + game::kTAC_Skipable) == 0 &&
			log_has("Camera scenes: LadderCam01 was unskippable; skippable now (TriggerActionCamera 0x"), "the tour (class 408) is skippable now; the other lock key untouched (logged)");
		draw("", "", true);
		CHECK(drew("Scene: LadderCam01 (unskippable, now skippable)"), "panel line");
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ other_key }); frame(1);
		CHECK(at<int32_t>(mem(tour) + game::kTAC_Skipable) == 0, "the tour ended (left the lock list): its flag back to 0");
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ tour }); frame(1);
		CHECK(at<int32_t>(mem(tour) + game::kTAC_Skipable) == 1, "locked again: 1");
		untick("Let me skip every camera scene (experimental)");
		CHECK(at<int32_t>(mem(tour) + game::kTAC_Skipable) == 0 && log_has("Camera scenes: 1 scene(s) unskippable again (box unticked)."), "untick: 0 back (logged)");
		at<int32_t>(mem(tour) + game::kTAC_Skipable) = 1; // a tour the game itself made skippable
		tick("Let me skip every camera scene (experimental)");
		untick("Let me skip every camera scene (experimental)");
		CHECK(at<int32_t>(mem(tour) + game::kTAC_Skipable) == 1, "a tour the game made skippable is left as it is");
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
		frame(1);
	}

	printf("  -- session stats: finisher / stomp / combo / throw sinks, best hit chain, copy to log, reset\n");
	{
		const uintptr_t lg = make_entity(cls_other, 0x100);
		at<uint32_t>(mem(ror) + game::kCR_Logic) = (uint32_t)lg;
		tick("Count session stats");
		log_mark();
		tick("Also count finishers, stomps, throws and named combos (experimental; 3 code hooks)");
		CHECK(at<uint8_t>(game::kLogFinisher) == 0xE9 && at<uint8_t>(game::kLogFinisher + 5) == 0x90 && at<uint8_t>(game::kLogCombo) == 0xE9 &&
			at<uint8_t>(game::kAchThrown) == 0xE9 && code_is(game::kAchThrown + 5, game::kSigAchThrown.bytes + 5, 11) &&
			log_has("Finisher / combo counts: hooks installed at 0x818042, 0x817AB6, 0x59A883"), "the three sinks patched (E9 rel32 [90]) (logged)");
		frame(1);
		uint32_t fa[4] = { (uint32_t)ror, (uint32_t)eA.e, (uint32_t)cstr_dup("finisher"), 0 };
		bool bal = false;
		const int fb0 = fk_fin_body;
		at<int32_t>(mem(lg) + game::kCRL_LastSpecial) = 3;
		call_h(game::kLogFinisher, heap(0x40), fa, &bal);
		at<int32_t>(mem(lg) + game::kCRL_LastSpecial) = 0x1D;
		call_h(game::kLogFinisher, heap(0x40), fa, &bal);
		CHECK(fk_fin_body == fb0 + 2 && bal, "finisher sink: the game's handler still runs (count, then the trampoline), stack balanced");
		uint32_t ca[4] = { (uint32_t)ror, 7, (uint32_t)heap(0x40), 0 };
		const int cb0 = fk_combo_body;
		call_h(game::kLogCombo, heap(0x40), ca, &bal);
		uint32_t ta[4] = { (uint32_t)eA.e, 0, 0, 0 };
		const int tb0 = fk_throw_body;
		call_h(game::kAchThrown, heap(0x40), ta, &bal);
		ta[1] = 1;
		call_h(game::kAchThrown, heap(0x40), ta, &bal); // Nite Owl threw (the AI partner)
		CHECK(fk_combo_body == cb0 + 1 && fk_throw_body == tb0 + 2 && bal, "combo and throw sinks: handlers ran");
		// best chain: hits by Rorschach at frames 100, 150, 300 (gap 180 at 60 fps), then 1000
		at<float>(0x00E14308) = 1.0f / 60.0f; frame(1);
		uintptr_t chainv = mk_enemy(33, 500.0f);
		for (uint32_t f : { 100u, 150u, 300u, 1000u })
		{
			at<uint32_t>(game::kFrameCounter) = f;
			dh(chainv, 5.0f, ror, 7);
		}
		draw("", "", true);
		CHECK(drew("Finishers: 1  Stomps: 1  Throws: 1  Combos: 1  Best chain: 3 hits") && drew("Partner: finishers 0  throws 1  combos 0"),
			"panel: 1 finisher, 1 stomp, 1 throw (Rorschach), 1 combo, best chain 3; the partner's throw apart");
		draw("Copy to log##stats", "", true); frame(1);
		CHECK(log_has("STATS finishers=1 stomps=1 throws=1 combos=1 best_chain=3 partner_finishers=0 partner_throws=1"), "Copy to log adds the new counts");
		draw("Reset##stats", "", true); frame(1);
		draw("", "", true);
		CHECK(drew("Finishers: 0  Stomps: 0  Throws: 0  Combos: 0  Best chain: 0 hits"), "Reset clears them");
		untick("Count session stats");
		const int fb1 = fk_fin_body;
		at<int32_t>(mem(lg) + game::kCRL_LastSpecial) = 3;
		call_h(game::kLogFinisher, heap(0x40), fa, &bal);
		draw("Count session stats", "", true); frame(1); draw("", "", true);
		CHECK(fk_fin_body == fb1 + 1 && drew("Finishers: 0  Stomps: 0"), "stats off: the sink only passes through (nothing counted)");
		untick("Count session stats");
		at<uint32_t>(game::kFrameCounter) = 0;
	}

	printf("  -- probes PA1..PA7: files, first line, auto-stop, nothing written to game memory\n");
	{
		at<uint32_t>(mem(eA.e) + game::kCR_Weapon) = (uint32_t)make_entity(cls_wpn, 0x40);
		Snap sn;
		for (uintptr_t e : { ror, nite, eA.e, eS.e, eT.e, eU.e }) // eB takes the probe's hits (its health changes)
		{
			snap_add(sn, e, 0x60); snap_add(sn, mem(e), 0x200);
		}
		for (uintptr_t e : { eA.handler, eA.beh, eA.ac, ac_r, ac_n })
			snap_add(sn, mem(e), 0x80);
		snap_add(sn, mem(pctrl), 0x100); snap_add(sn, mem(charlib), 0x40);
		sbh_calls.clear();
		const int sends0 = (int)sbh_calls.size();
		log_mark();
		for (int i = 0; i < 7; ++i)
		{
			char lab[400];
			static const char *const labels[7] = {
				"ai_npc: every active character's AI / behaviour / animation fields, twice a second for 20 s (use with practice or dance)",
				"ai_anim_tree: the animation class tree of the nearest enemy and of your hero (state names and ids; one snapshot)",
				"ai_swap: player controls, heroes and camera, twice a second for 10 s (again after each swap step while ticked)",
				"ai_hits: every hit for 60 s with the victim's animation state, the attacker's special action and the log sinks",
				"ai_scene: the camera scenes that lock you (4 times a second while locked, 60 s; try the skip button)",
				"ai_speed: your hero's speed every frame for 5 s (run straight with hero speed on)",
				"ai_weapons: every character's weapon and its members (one snapshot; after taking or dropping a weapon)" };
			snprintf(lab, sizeof(lab), "%s##aiprobe%d", labels[i], i);
			draw(lab, "", true);
		}
		frame(1);
		at<uint32_t>(game::kFrameCounter) = 77;
		for (int k = 0; k < 6; ++k) { Sleep(100); dh(eB.e, 1.0f, ror, 3); frame(1); }
		std::string tree = newest_probe("ai_anim_tree"), wpn = newest_probe("ai_weapons");
		CHECK(tree.rfind("watchmen_menu 0.2.0 probe ai_anim_tree v1 ", 0) == 0 && tree.find(" level 9\r\n") != std::string::npos &&
			tree.find("nearest enemy 0x") != std::string::npos && tree.find("your hero 0x") != std::string::npos && log_has("Probe ai_anim_tree: wrote "),
			"PA2 ai_anim_tree: first line 'watchmen_menu 0.2.0 probe ai_anim_tree v1 <time> frame <n> level 9', nearest enemy and hero, finished at once");
		CHECK(wpn.rfind("watchmen_menu 0.2.0 probe ai_weapons v1 ", 0) == 0 && wpn.find("weapon members +0x00..+0x34") != std::string::npos &&
			log_has("Probe ai_weapons: wrote "), "PA7 ai_weapons: one snapshot with the weapon's members");
		Sleep(5100); frame(2);
		std::string sp = newest_probe("ai_speed");
		CHECK(sp.rfind("watchmen_menu 0.2.0 probe ai_speed v1 ", 0) == 0 && sp.find(" anim +0x08 1.000 +0x10C 1.000") != std::string::npos &&
			log_has("Probe ai_speed: wrote "), "PA6 ai_speed: per-frame lines, stopped by itself after 5 s");
		std::string hits_running = newest_probe("ai_hits");
		CHECK(hits_running.find("hit frame 77 victim 0x") != std::string::npos && hits_running.find("(other) inflictor 0x") != std::string::npos &&
			hits_running.find("victim state at hit -1") != std::string::npos, "PA4 ai_hits: one line per hit with the victim's state id (unreadable here: -1)");
		CHECK(hits_running.find("# DecreaseHealth exit hook 0x696203 (the hit records): installed") != std::string::npos,
			"PA4 header: the DecreaseHealth exit hook state (the probe installs it when 'Count session stats' never did)");
		// switch the four running probes off by unticking them
		draw("", "ai_npc: every active character's AI / behaviour / animation fields, twice a second for 20 s (use with practice or dance)##aiprobe0|"
			"ai_swap: player controls, heroes and camera, twice a second for 10 s (again after each swap step while ticked)##aiprobe2|"
			"ai_hits: every hit for 60 s with the victim's animation state, the attacker's special action and the log sinks##aiprobe3|"
			"ai_scene: the camera scenes that lock you (4 times a second while locked, 60 s; try the skip button)##aiprobe4", true);
		frame(1);
		const std::string npc = newest_probe("ai_npc"), swp = newest_probe("ai_swap"), hits = newest_probe("ai_hits"), scn = newest_probe("ai_scene");
		CHECK(npc.rfind("watchmen_menu 0.2.0 probe ai_npc v1 ", 0) == 0 && npc.find("  handler 0x") != std::string::npos &&
			npc.find("  anim ctrl +0x08 1.000 +0x10C 1.000") != std::string::npos && npc.find("forced 0x") != std::string::npos,
			"PA1 ai_npc: per character the handler, active root, forced state block and AnimationCtrl fields");
		CHECK(swp.find(" ctrl[0] 0x") != std::string::npos || swp.find("PlayerManager 0x") != std::string::npos, "PA3 ai_swap: PlayerManager and controls");
		CHECK(hits.find("SessionLogCtrl 0x") != std::string::npos && scn.rfind("watchmen_menu 0.2.0 probe ai_scene v1 ", 0) == 0,
			"PA4 header (log sinks) and PA5 file");
		CHECK(log_has("Probe ai_npc: wrote ") && log_has("(switched off)") && log_has("Probe ai_hits: wrote "), "unticked probes finish with 'switched off' (logged)");
		CHECK(snap_diff(sn) == 0 && sbh_calls.size() == (size_t)sends0, "the probes wrote nothing to game memory and sent no engine command");
		at<uint32_t>(mem(eA.e) + game::kCR_Weapon) = 0;
		at<uint32_t>(game::kFrameCounter) = 0;
	}

	printf("  -- 'Switch everything off' with practice, hero speed and camera scenes on\n");
	{
		tick("Practice mode: enemies stand still and take hits (experimental)");
		update(); frame(1);
		set_slider("Hero speed##ai", 1.25f); tick("Change hero speed (not game speed)##ai");
		const uintptr_t tour = make_entity(cls_tour, 0x80);
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ tour });
		tick("Let me skip every camera scene (experimental)");
		CHECK(at<float>(mem(ac_r) + game::kACW_CharSpeed) == 1.25f && at<int32_t>(mem(tour) + game::kTAC_Skipable) == 1 && at<float>(mem(eA.e) + 0x68) == 1.0f,
			"before: hero speed 1.25, tour skippable, dummies kept alive");
		sbh_calls.clear();
		log_mark();
		draw("Switch everything off", "", true); frame(1);
		CHECK(at<float>(mem(ac_r) + game::kACW_CharSpeed) == 1.0f && at<int32_t>(mem(tour) + game::kTAC_Skipable) == 0 && sbh_calls.empty(),
			"switched off: hero speed and the tour flag back at once; the AI resumes after the next update");
		update(); frame(1);
		const SbhCall *p = find_call((uint32_t)eA.handler, game::kHashSetPause);
		CHECK(p && argu(*p, 0) == 0 && at<float>(mem(eA.e) + 0x68) == 0.0f && log_has("AI and heroes: every box off (practice: 2 enemies resumed after the next update"),
			"after the update: set_pause(0), m_nminhealth back (logged)");
		draw("", "", true);
		CHECK(drew("[ ] Practice mode: enemies stand still and take hits (experimental)") && drew("[ ] Change hero speed (not game speed)##ai") &&
			drew("[ ] Let me skip every camera scene (experimental)") && drew("[ ] Allow dance / taunt commands (experimental)") &&
			drew("[ ] Also count finishers, stomps, throws and named combos (experimental; 3 code hooks)"), "every ai box unticked");
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
	}

	printf("  -- settings file [ai], hotkey slots, a changed react site disables only practice's react gate\n");
	{
		set_slider("Hero speed##ai", 1.25f); tick("Change hero speed (not game speed)##ai");
		open_overlay(nullptr, true, 0); frame(1); open_overlay(nullptr, false, 0); frame(1); // closing the menu saves the settings file
		CHECK(ini_file_has("[ai]\r\nhero_speed_on=1\r\nhero_speed=1.25\r\nhero_speed_partner=0\r\nskip_tours=0\r\nstats_extra=0\r\ndance_radius=15.00\r\nclear_radius=30.00\r\n") &&
			ini_file_has("fly=\r\ngun_turn_left=\r\ngun_turn_right=\r\ngun_tilt_up=\r\ngun_tilt_down=\r\ngun_closer=\r\ngun_farther=\r\npractice=\r\nclear_room=\r\nswap_heroes=\r\nhero_speed=\r\n"),
			"settings file: the [ai] keys, four unbound hotkey slots (after the six unbound gun-turning slots of preview22)");
		untick("Change hero speed (not game speed)##ai");
		draw("", "", true);
		CHECK(drew("(hotkey not bound)") && drew("AI and heroes: practice, dance, clear room, hero speed, swap, weapons, scenes"), "section header and hotkey hints drawn");
	}
	// the live patches, for the stale-patch test after unload (host.cpp, fourth load)
	memcpy(g_ai_patched[0], reinterpret_cast<void *>(game::kEnemyReact), 6); memcpy(g_ai_patched[1], reinterpret_cast<void *>(game::kLogFinisher), 6);
	memcpy(g_ai_patched[2], reinterpret_cast<void *>(game::kLogCombo), 6); memcpy(g_ai_patched[3], reinterpret_cast<void *>(game::kAchThrown), 5);
	CHECK(g_ai_patched[0][0] == 0xE9 && g_ai_patched[1][0] == 0xE9 && g_ai_patched[2][0] == 0xE9 && g_ai_patched[3][0] == 0xE9,
		"the four ai patches stay in place until unload (gates closed)");
	// back to what the later tests expect
	fk_sbh_profile = nullptr;
	at<uint32_t>(mem(charlib) + 0x14) = keep_play; at<uint32_t>(mem(charlib) + 0x18) = keep_act;
	at<uint32_t>(mem(pctrl) + 0x9C) = keep_lock; at<uint32_t>(game::kWorldLib) = keep_wl; at<float>(killnode + 0x8C) = -5.0f;
	at<uint32_t>(mem(ror) + 0x04) = 0; at<uint32_t>(mem(nite) + 0x04) = 0; at<uint32_t>(mem(ror) + game::kCR_Logic) = 0;
	at<uint32_t>(mem(ror) + 0x88) = (uint32_t)pctrl; at<uint32_t>(mem(nite) + 0x88) = 0;
	set_pos(ror, 1.5f, 2.5f, -3.0f); set_pos(nite, 3.0f, 2.5f, -4.0f);
	hp(ror) = 60.0f;
	frame(2);
	// the overlays group leaves the engine log on for the unload test below ('Switch everything off' above turned it off)
	tick("Capture engine messages (re-enables 212 compiled-out prints; experimental)");
}
