// host_misc.inc - 0.2.0-preview6 misc group: the self-test block (included inside selftest() in host.cpp, after the ai_heroes group's
// block). Fake SoundLib / SoundCtrl / sound groups / SettingsState at the real addresses, the fake ReShade runtime of reshade_stub.cpp, a fake
// KeyboardWin32 at [0xD91D1C]; NOT the game, NOT ReShade.
printf("== 0.2.0-preview6 misc group: sound toggles, ReShade self-test, input test, probes M1 / M2\n");
{
	auto clock_add = (void (*)(unsigned))GetProcAddress(addon, "wm_test_ms_clock_add");
	auto rt_on = (void (*)(bool))GetProcAddress(stub, "Stub_SetRuntime");
	auto set_fake = (void (*)(const char *, unsigned long long))GetProcAddress(stub, "Stub_SetFake");
	auto set_paths = (void (*)(const char *, const char *))GetProcAddress(stub, "Stub_SetPaths");
	auto get_fake = (void *(*)(const char *))GetProcAddress(stub, "Stub_GetFake");
	auto forbidden = (int (*)(char *, int))GetProcAddress(stub, "Stub_ForbiddenCalls");
	auto fake_counts = (int (*)(int))GetProcAddress(stub, "Stub_FakeCounts");
	auto clipf = (void (*)(char *, int))GetProcAddress(stub, "Stub_Clipboard");
	CHECK(clock_add && rt_on && set_fake && set_paths && get_fake && forbidden && fake_counts && clipf,
		"misc test controls found (wm_test_ms_clock_add, Stub_SetRuntime / SetFake / SetPaths / GetFake / ForbiddenCalls / FakeCounts)");
	CHECK(log_text().find(", sound toggles ok, game keyboard ok") != std::string::npos, "start-up check: the nine sound signatures and the two keyboard signatures match");
	open_overlay(nullptr, false, 0);
	for (int vk = 0; vk < 256; ++vk) set_key(vk, 0);
	auto argf = [](const SbhCall &c) { return c.a[0]; };

	// ---------------------------------------------------------------- fake SoundLib -> SoundCtrl, 12 named groups, SettingsState, dirty list
	static uintptr_t s_sc = 0, s_grp[12];
	static float s_set[4]; // Options volumes: master, effects, voice, music
	const uintptr_t soundlib = make_entity(cls_other, 0x40), sc = make_entity(cls_other, 0x200);
	s_sc = sc;
	const uintptr_t sc_ct = at<uint32_t>(sc + 4);
	at<uint32_t>(sc_ct + 0x10) = (uint32_t)(uintptr_t)"SoundCtrl(SoundSystemNode)";
	at<uint32_t>(mem(soundlib) + 0) = (uint32_t)sc;
	const uint32_t keep_sl = at<uint32_t>(game::kSoundLib);
	at<uint32_t>(game::kSoundLib) = (uint32_t)soundlib;
	static const char *const kGrpName[12] = { "Master", "MenuMaster", "Effects", "MenuEffects", "ProcessedEffects", "Voice", "MenuVoice", "ProcessedVoice", "Music",
		"MenuMusic", "EnemyVoices", "ProcessorEffects" };
	static const int kParent[12] = { -1, -1, 0, 1, 0, 0, 1, 0, 0, 1, 5, 2 }; // enemy voices under voice: what probe M1 is to settle in the game
	std::vector<uintptr_t> all_grp;
	for (int k = 0; k < 12; ++k)
	{
		s_grp[k] = make_entity(cls_other, 0x40);
		at<uint32_t>(at<uint32_t>(s_grp[k] + 4) + 0x10) = (uint32_t)(uintptr_t)"SoundGroup";
		at<uint32_t>(s_grp[k] + 0x20) = (uint32_t)(uintptr_t)kGrpName[k];
		at<float>(s_grp[k] + 0x9C) = 1.0f;
		at<uint32_t>(mem(sc) + 0x28 + 4 * k) = (uint32_t)s_grp[k];
		all_grp.push_back(s_grp[k]);
	}
	for (int k = 0; k < 12; ++k)
		at<uint32_t>(s_grp[k] + 0x58) = kParent[k] < 0 ? 0u : (uint32_t)(s_grp[kParent[k]] + 0x58);
	at<uint32_t>(mem(sc) + 0x24) = (uint32_t)make_list(all_grp);
	for (uint32_t o = 0x90; o <= 0x9C; o += 4) at<float>(mem(sc) + o) = 1.0f;
	at<float>(mem(sc) + 0x08) = 1.0f;
	const uintptr_t ss = make_entity(cls_other, 0x80);
	s_set[0] = 0.9f, s_set[1] = 1.0f, s_set[2] = 0.7f, s_set[3] = 0.8f;
	at<float>(mem(ss) + 0x18) = s_set[0]; at<float>(mem(ss) + 0x1C) = s_set[1]; at<float>(mem(ss) + 0x20) = s_set[2]; at<float>(mem(ss) + 0x24) = s_set[3];
	const uint32_t keep_gsc_ss = at<uint32_t>(mem(gsc) + 0x0C), keep_gsc_dirty = at<uint32_t>(mem(gsc) + 0x10);
	at<uint32_t>(mem(gsc) + 0x0C) = (uint32_t)ss;
	const uintptr_t dirty = make_list({ 0 });
	at<uint32_t>(mem(gsc) + 0x10) = (uint32_t)dirty;
	// the fake game's SoundCtrl.command_set_{effects,music,voice}_volume: factor -> members, factor x Options volume -> its groups (+0x9C)
	fk_sbh_profile = [](uint32_t self, uint32_t hash, void *args) -> int {
		if (self != s_sc || !args)
			return 2;
		const float f = *static_cast<const float *>(args);
		int fo = 0, setting = 0;
		std::vector<int> g;
		if (hash == game::kHashSetMusicVol) fo = 0x98, setting = 3, g = { 8, 9 };
		else if (hash == game::kHashSetEffectsVol) fo = 0x94, setting = 1, g = { 2, 3, 4 };
		else if (hash == game::kHashSetVoiceVol) fo = 0x9C, setting = 2, g = { 5, 6, 7 };
		else return 2;
		at<float>(mem(self) + fo) = f;
		for (int k : g) at<float>(s_grp[k] + 0x9C) = f * s_set[setting];
		return 1;
	};
	auto sc_calls = [&](uint32_t hash) { int n = 0; for (const SbhCall &c : sbh_calls) n += c.self == (uint32_t)sc && c.hash == hash; return n; };
	auto last_sc = [&](uint32_t hash) -> const SbhCall * { const SbhCall *r = nullptr; for (const SbhCall &c : sbh_calls) if (c.self == (uint32_t)sc && c.hash == hash) r = &c; return r; };
	sbh_calls.clear();
	frame(2);

	printf("  -- sound: music off / back, re-apply after a reset, back-off, levels, refusals, Switch everything off\n");
	{
		draw("", "", true);
		CHECK(drew("Sound: music 100 % (Options 80 %), effects 100 % (Options 100 %), voice 100 % (Options 70 %)") && sbh_calls.empty(),
			"nothing ticked: status from SoundCtrl's factors and SettingsState, nothing sent");
		CHECK(drew("[ ] Music off##qt") && drew("[ ] Music off##snd") && drew("Music level##snd = 1.00") && drew("(All game sound off##snd)") &&
			drew("(Sound back to normal##snd)") && drew("Videos keep their sound. The master volume is the game's fade channel and is left alone."),
			"quick toggle and the Sound section drawn");
		const std::vector<uint8_t> ss0(reinterpret_cast<uint8_t *>(mem(ss)), reinterpret_cast<uint8_t *>(mem(ss)) + 0x80);
		const std::vector<uint8_t> d0(reinterpret_cast<uint8_t *>(dirty), reinterpret_cast<uint8_t *>(dirty) + 16);
		const uint32_t d0e = at<uint32_t>(at<uint32_t>(at<uint32_t>(dirty) + 4));
		log_mark();
		tick("Music off##snd");
		CHECK(sc_calls(game::kHashSetMusicVol) == 0, "music off: nothing sent from 'present' (queued for after the update)");
		update();
		const SbhCall *c = last_sc(game::kHashSetMusicVol);
		CHECK(sc_calls(game::kHashSetMusicVol) == 1 && c && argf(*c) == 0.0f && sbh_calls.size() == 1,
			"after the update: one SendByHash(SoundCtrl, command_set_music_volume 0x683EB0F3, 0.0) and nothing else");
		frame(1);
		CHECK(log_has("Sound: music off (SoundCtrl factor 0.00; music groups 0.00 / 0.00; your Options volume 0.80 is unchanged and nothing is saved)."),
			"next frame: verified and logged (factor and both music groups 0, Options 0.80 named)");
		CHECK(memcmp(ss0.data(), reinterpret_cast<void *>(mem(ss)), 0x80) == 0 && memcmp(d0.data(), reinterpret_cast<void *>(dirty), 16) == 0 &&
			at<uint32_t>(at<uint32_t>(at<uint32_t>(dirty) + 4)) == d0e && d0e == 0, "SettingsState and GameStateCtrl's _tisdirtylist byte-identical (SETTINGS.kpw is not re-saved)");
		draw("", "", true);
		CHECK(drew("[x] Music off##qt") && drew("[x] Music off##snd") && drew("Sound: music 0 % (Options 80 %)"), "both boxes ticked; status music 0 %%");
		// the game puts the factor back to 1.0 (audio options menu / settings reload): re-applied once 1 s passed and the last send is >= 3 s ago
		log_mark();
		at<float>(mem(sc) + 0x98) = 1.0f;
		frame(1);
		clock_add(500); frame(1);
		CHECK(sc_calls(game::kHashSetMusicVol) == 1, "reset seen: nothing within the first second");
		clock_add(2600); frame(1); update();
		CHECK(sc_calls(game::kHashSetMusicVol) == 2 && argf(*last_sc(game::kHashSetMusicVol)) == 0.0f &&
			log_has("Sound: the game reset the music level (Options menu or settings reload); applying 0 % again."), "re-applied after the update (logged)");
		frame(1);
		for (int r = 0; r < 2; ++r) // two more resets in a row (the audio options menu rewrites it every frame)
		{
			at<float>(mem(sc) + 0x98) = 1.0f;
			frame(1); clock_add(3100); frame(1); update(); frame(1);
		}
		CHECK(sc_calls(game::kHashSetMusicVol) == 4 && count_in_log("the game reset the music level") == 1, "3 resends in 10 s; the reset logged once for the episode");
		at<float>(mem(sc) + 0x98) = 1.0f;
		frame(1); clock_add(3100); frame(1); update(); frame(1);
		draw("", "", true);
		CHECK(sc_calls(game::kHashSetMusicVol) == 4 && log_has("Sound: paused 15 s while the game's audio options are open (the music level was reset 3 times in 10 s).") &&
			drew("paused while the game's audio options are open"), "a 4th reset within 10 s: paused 15 s instead (logged, status)");
		clock_add(16000); frame(1);
		log_mark();
		untick("Music off##snd"); update(); frame(1);
		c = last_sc(game::kHashSetMusicVol);
		CHECK(c && argf(*c) == 1.0f && log_has("Sound: music back to 100 % (SoundCtrl factor 1.00; groups 0.80 / 0.80)."), "unticked: 1.0 sent at once, groups back to the Options volume");
		log_mark();
		set_slider("Effects level##snd", 0.5f); draw("", "", true); frame(1); update(); frame(1);
		c = last_sc(game::kHashSetEffectsVol);
		CHECK(c && argf(*c) == 0.5f && at<float>(s_grp[2] + 0x9C) == 0.5f &&
			log_has("Sound: effects at 50 % (SoundCtrl factor 0.50; effects groups 0.50 / 0.50 / 0.50; your Options volume 1.00 is unchanged and nothing is saved)."),
			"effects level 0.5: factor 0.5 sent, the three effects groups follow");
		set_slider("Effects level##snd", 3.0f); draw("", "", true); draw("", "", true); frame(1); update(); frame(1);
		CHECK(drew("Effects level##snd = 1.00") && argf(*last_sc(game::kHashSetEffectsVol)) == 1.0f, "a level of 3 is clamped to 1.00 (1.0 sent)");
		// Switch everything off: 1.0 for every category whose factor is not 1
		tick("Voice off##snd"); update(); frame(1);
		CHECK(at<float>(mem(sc) + 0x9C) == 0.0f && at<float>(s_grp[5] + 0x9C) == 0.0f, "voice off: factor 0, voice groups 0");
		const int nv = sc_calls(game::kHashSetVoiceVol);
		log_mark();
		draw("Switch everything off", "", true); frame(1); update(); frame(1);
		draw("", "", true);
		CHECK(sc_calls(game::kHashSetVoiceVol) == nv + 1 && argf(*last_sc(game::kHashSetVoiceVol)) == 1.0f && at<float>(s_grp[5] + 0x9C) == 0.7f &&
			drew("[ ] Voice off##snd") && log_has("Sound and ReShade test: every box off"), "Switch everything off: voice box off, 1.0 sent after the next update (logged)");
		// refusals: not a SoundCtrl / no SettingsState: nothing sent, the reason shown
		at<uint32_t>(sc_ct + 0x10) = (uint32_t)(uintptr_t)"SoundSystem";
		const size_t n0 = sbh_calls.size();
		tick("Music off##snd"); update(); frame(1);
		draw("", "", true);
		CHECK(sbh_calls.size() == n0 && drew("Sound: not available yet (the SoundLib's first member is not a SoundCtrl (type 'SoundSystem')).") ,
			"the SoundLib's member is not a SoundCtrl: nothing sent, reason shown");
		at<uint32_t>(sc_ct + 0x10) = (uint32_t)(uintptr_t)"SoundCtrl(SoundSystemNode)";
		at<uint32_t>(mem(gsc) + 0x0C) = 0;
		frame(1); update(); frame(1);
		draw("", "", true);
		CHECK(sbh_calls.size() == n0 && drew("GameStateCtrl / SettingsState not found"), "no SettingsState (the handler reads the Options volume there): refused");
		at<uint32_t>(mem(gsc) + 0x0C) = (uint32_t)ss;
		frame(1); update(); frame(1);
		CHECK(sbh_calls.size() == n0 + 1 && argf(sbh_calls.back()) == 0.0f, "preconditions back: the waiting music off is sent");
		untick("Music off##snd"); update(); frame(1);
		CHECK(at<float>(mem(sc) + 0x98) == 1.0f, "music back on");
		// settings file and hotkey slots
		open_overlay(nullptr, true, 0); frame(1); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_file_has("[sound]\r\nmusic_off=0\r\neffects_off=0\r\nvoice_off=0\r\nmusic_level=1.00\r\neffects_level=1.00\r\nvoice_level=1.00\r\n") &&
			ini_file_has("hero_speed=\r\nmusic=\r\nall_sound=\r\n"), "settings file: the [sound] keys; two unbound hotkey slots");
		CHECK(at<float>(mem(sc) + 0x90) == 1.0f, "the master factor (the game's fade channel) is never touched");
	}

	printf("  -- build 11: mouse camera sensitivity (SettingsState +0x34 = the game's value for the Options setting x the multiplier)\n");
	{
		auto game_val = [](int i) { return (float)((double)i / 10.0 * 0.049000002443790436 + 0.0010000000474974513); };
		at<int32_t>(mem(ss) + 0x30) = 5; at<float>(mem(ss) + 0x34) = game_val(5);
		frame(1); draw("", "", true);
		CHECK(drew("Mouse: the game's own sensitivity (Options 5 = 0.0255).") && drew("[ ] Change mouse camera sensitivity##mouse") &&
			at<float>(mem(ss) + 0x34) == game_val(5), "box off: the game's value shown (Options 5 = 0.0255), nothing written");
		log_mark();
		CHECK(at<uint8_t>(game::kMouseYSite) == 0xD9, "before: 0x763482 holds the game's 'fchs; fmul [ebp+8]' (no patch while not needed)");
		set_slider("Horizontal##mouse", 2.0f); tick("Change mouse camera sensitivity##mouse"); frame(1); draw("", "", true);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(5) * 2.0f && at<int32_t>(mem(ss) + 0x30) == 5 &&
			log_has("Mouse sensitivity: x2.00 on Options 5: 0.0510 (the game's 0.0255; like Options 10.2, the game's slider ends at 10).") &&
			drew("Mouse: horizontal x2.00 on Options 5 = 0.0510 (the game's own 0.0255; like Options 10.2 of 10); vertical x1.00."), "x2 on Options 5: +0x34 = 2 x 0.0255, +0x30 unchanged, logged");
		// the Options slider: the game writes its own value for 10; the add-on applies x2 again at the next frame
		log_mark();
		at<int32_t>(mem(ss) + 0x30) = 10; at<float>(mem(ss) + 0x34) = game_val(10); frame(1);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(10) * 2.0f && log_has("Mouse sensitivity: the game wrote its own value (0.0500, Options 10:") &&
			log_has("Mouse sensitivity: x2.00 on Options 10: 0.1000"), "Options set to 10 by the game: x2 applied again (0.1000), logged");
		frame(3);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(10) * 2.0f, "steady: nothing more to write");
		set_slider("Horizontal##mouse", 50.0f); draw("", "", true); frame(1); draw("", "", true);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(10) * 8.0f && drew("Horizontal##mouse = 8.00"), "a multiplier of 50 is clamped to x8");
		log_mark();
		untick("Change mouse camera sensitivity##mouse"); frame(1);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(10) && log_has("Mouse sensitivity OFF: the game's own value for Options 10 back (0.0500)."), "untick: the game's value back, logged");
		set_slider("Horizontal##mouse", 3.0f); tick("Change mouse camera sensitivity##mouse"); frame(1);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(10) * 3.0f, "x3 on again");
		draw("Switch everything off", "", true); frame(1); frame(1); draw("", "", true);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(10) && drew("[ ] Change mouse camera sensitivity##mouse") && drew("Horizontal##mouse = 3.00"),
			"Switch everything off: box off, the game's value back, the multiplier kept");
		open_overlay(nullptr, true, 0); frame(1); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_file_has("[mouse]\r\non=0\r\nmultiplier=3.00\r\nvertical_total=1.00\r\ninvert_vertical=0\r\n"), "settings file: the [mouse] keys");
		// vertical factor / inversion: the 5-byte patch at 0x763482 goes in when first needed; the thunk does the game's two instructions + one
		auto ythunk = (uintptr_t (*)())GetProcAddress(addon, "wm_test_mouse_y_thunk");
		CHECK(ythunk && at<uint8_t>(game::kMouseYSite) == 0xE8, "0.2.0-preview16: the patch went in at the first x2 (horizontal x2, vertical x1 differ)");
		if (ythunk)
		{
			const uintptr_t th = ythunk();
			CHECK(host_call_y(th, 0.025f, 3.0f) == -3.0f * 0.025f, "the thunk with factor 1.0: exactly the game's -y x sensitivity");
			log_mark();
			// 0.2.0-preview16: vertical is its own multiplier; the patch applies vertical / horizontal (horizontal is x3 here)
			set_slider("Vertical##mouse", 6.0f); tick("Invert vertical##mouse"); tick("Change mouse camera sensitivity##mouse"); frame(1); draw("", "", true);
			int32_t rel = 0;
			memcpy(&rel, reinterpret_cast<void *>(game::kMouseYSite + 1), 4);
			CHECK(at<uint8_t>(game::kMouseYSite) == 0xE8 && game::kMouseYSite + 5 + rel == th &&
				log_has("Mouse sensitivity: vertical x6.00 (horizontal x3.00), inverted."), "vertical x6 inverted with horizontal x3: 'call thunk' at 0x763482, logged");
			CHECK(host_call_y(th, 0.025f, 3.0f) == (-3.0f * 0.025f) * -2.0f && drew("; vertical x6.00, inverted."),
				"the thunk gives -y x sensitivity x -2 (x6 / x3 on top of the horizontal x3, inverted); the panel says so");
			untick("Invert vertical##mouse"); draw("x3##mousev4", "", true); frame(1);
			CHECK(host_call_y(th, 0.025f, 3.0f) == -3.0f * 0.025f && at<uint8_t>(game::kMouseYSite) == 0xE8,
				"vertical preset x3 = horizontal x3, not inverted: the game's exact result on top of +0x34 (the patch stays)");
			draw("x1##mouseh1", "", true); frame(1);
			CHECK(at<float>(mem(ss) + 0x34) == game_val(10) && host_call_y(th, 0.025f, 3.0f) == -3.0f * 0.025f * 3.0f,
				"horizontal preset x1: +0x34 = the game's own value; vertical keeps x3 through the patch");
			draw("x3##mouseh4", "", true); frame(1);
			set_slider("Vertical##mouse", 0.5f); draw("", "", true); frame(1);
			untick("Change mouse camera sensitivity##mouse"); frame(1);
			CHECK(host_call_y(th, 0.025f, 3.0f) == -3.0f * 0.025f, "box off: factor 1.0 again even with vertical x0.5 set");
			set_slider("Vertical##mouse", 1.0f); draw("", "", true); frame(1);
		}
		at<int32_t>(mem(gsc) + 0x0C) = 0; tick("Change mouse camera sensitivity##mouse"); frame(1); draw("", "", true);
		CHECK(drew("Mouse: not available yet (GameStateCtrl / SettingsState not found)."), "no SettingsState: nothing written, the reason shown");
		at<int32_t>(mem(gsc) + 0x0C) = (int32_t)ss; untick("Change mouse camera sensitivity##mouse"); frame(1);
		CHECK(at<float>(mem(ss) + 0x34) == game_val(10), "SettingsState back, box off: the game's value");
	}

	printf("  -- probe M1 (audio groups): read only, 3 samples\n");
	{
		auto snap = [&]() {
			std::vector<uint8_t> v(reinterpret_cast<uint8_t *>(mem(sc)), reinterpret_cast<uint8_t *>(mem(sc)) + 0xA4);
			for (int k = 0; k < 12; ++k) v.insert(v.end(), reinterpret_cast<uint8_t *>(s_grp[k]), reinterpret_cast<uint8_t *>(s_grp[k]) + 0x100);
			v.insert(v.end(), reinterpret_cast<uint8_t *>(mem(ss)), reinterpret_cast<uint8_t *>(mem(ss)) + 0x40);
			return v;
		};
		const std::vector<uint8_t> before = snap();
		const size_t n0 = sbh_calls.size();
		log_mark();
		draw("Write audio probe##m1", "", true); frame(62);
		const std::string pf = newest_probe("audio");
		CHECK(pf.compare(0, 35, "watchmen_menu 0.2.0 probe audio v1 ") == 0 && pf.find("== sample now") != std::string::npos &&
			pf.find("== sample 2 frames later") != std::string::npos && pf.find("== sample 60 frames later") != std::string::npos &&
			log_has("Probe audio: finished"), "file audio_*.log: header, 3 samples (now, +2, +60 frames), logged");
		CHECK(pf.find("SoundCtrl entity") != std::string::npos && pf.find("type 'SoundCtrl(SoundSystemNode)'") != std::string::npos &&
			pf.find("factors: master +0x90 1.0000, effects +0x94 1.0000, music +0x98 1.0000, voice +0x9C 1.0000") != std::string::npos,
			"SoundCtrl and its four factors");
		CHECK(pf.find("+0x50 enemy voices     entity") != std::string::npos && pf.find("name 'EnemyVoices'") != std::string::npos &&
			pf.find("(+0x3C voice)") != std::string::npos && pf.find("_esoundgrouplist +0x24") != std::string::npos && pf.find("list[11]") != std::string::npos,
			"the named groups with their parent (enemy voices -> +0x3C voice) and the group list");
		CHECK(pf.find("SettingsState members") != std::string::npos && pf.find("music +0x24 0.8000") != std::string::npos &&
			pf.find("element 0 = 0x00000000") != std::string::npos, "SettingsState volumes and the save flag (element 0 of _tisdirtylist)");
		CHECK(snap() == before && sbh_calls.size() == n0, "read only: SoundCtrl, the groups and SettingsState unchanged, no engine call");
		draw("", "", true);
		CHECK(drew("Probe audio: wrote "), "panel: the file named");
	}

	printf("  -- ReShade self-test with the stub's fake runtime: environment, config, techniques, compile log, depth buffers, timing, screenshot\n");
	{
		char cwd[MAX_PATH];
		GetCurrentDirectoryA(MAX_PATH, cwd);
		const std::string base = std::string(cwd) + "\\rsbase\\";
		CreateDirectoryA("rsbase", nullptr);
		CreateDirectoryA("rsbase\\reshade-shaders", nullptr);
		CreateDirectoryA("rsbase\\reshade-shaders\\Shaders", nullptr);
		CreateDirectoryA("rsbase\\reshade-shaders\\Shaders\\sub", nullptr);
		wtext("rsbase\\reshade-shaders\\Shaders\\SMAA.fx", "technique SMAA {}");
		wtext("rsbase\\reshade-shaders\\Shaders\\DisplayDepth.fx", "technique DisplayDepth {}");
		wtext("rsbase\\reshade-shaders\\Shaders\\Extra.fx", "// include only");
		wtext("rsbase\\reshade-shaders\\Shaders\\sub\\Deep.fx", "// fails to compile");
		wtext("rsbase\\reshade-shaders\\Shaders\\ReShade.fxh", "// header");
		{
			const std::vector<uint8_t> lg = read_file("fixtures\\ReShade_sample.log"), ini = read_file("fixtures\\ReShade_sample.ini");
			CHECK(!lg.empty() && !ini.empty(), "the sample ReShade.log / ReShade.ini fixtures are there");
			wtext("rsbase\\ReShade.log", std::string(lg.begin(), lg.end()));
			wtext("rsbase\\ReShade.ini", std::string(ini.begin(), ini.end()));
		}
		set_paths(base.c_str(), (base + "ReShade.ini").c_str());
		auto *dev = static_cast<reshade::api::device *>(get_fake("device"));
		auto *queue = get_fake("queue");
		auto *rtp = static_cast<reshade::api::effect_runtime *>(get_fake("runtime"));
		auto *cmd = static_cast<reshade::api::command_list *>(get_fake("cmd"));
		// the depth-stencil table: events as ReShade raises them for CreateDepthStencilSurface after Generic Depth's INTZ replacement
		typedef void (*InitRes_t)(reshade::api::device *, const reshade::api::resource_desc &, const reshade::api::subresource_data *, reshade::api::resource_usage,
			reshade::api::resource);
		typedef void (*DestroyRes_t)(reshade::api::device *, reshade::api::resource);
		typedef void (*InitView_t)(reshade::api::device *, reshade::api::resource, reshade::api::resource_usage, const reshade::api::resource_view_desc &, reshade::api::resource_view);
		auto ev_init = (InitRes_t)get_event((uint32_t)reshade::addon_event::init_resource);
		auto ev_destroy = (DestroyRes_t)get_event((uint32_t)reshade::addon_event::destroy_resource);
		auto ev_view = (InitView_t)get_event((uint32_t)reshade::addon_event::init_resource_view);
		CHECK(ev_init && ev_destroy && ev_view && !get_event((uint32_t)reshade::addon_event::draw),
			"init / destroy resource and init view registered at start-up; the per-frame events not yet (only with a test)");
		using reshade::api::resource_desc;
		using reshade::api::resource_type;
		using reshade::api::format;
		using reshade::api::memory_heap;
		const auto U = [](uint32_t u) { return static_cast<reshade::api::resource_usage>(u); };
		const reshade::api::resource_view_desc vd(format::intz);
		ev_init(dev, resource_desc(resource_type::texture_2d, 1920, 1080, 1, 1, format::intz, 1, memory_heap::gpu_only, U(0xF0)), nullptr, U(0x30), { 0x5000 });
		ev_view(dev, { 0x5000 }, U(0x30), vd, { 0x5001 });
		ev_init(dev, resource_desc(resource_type::texture_2d, 960, 540, 1, 1, format::intz, 1, memory_heap::gpu_only, U(0xF0)), nullptr, U(0x30), { 0x6000 });
		ev_view(dev, { 0x6000 }, U(0x30), vd, { 0x6001 });
		ev_init(dev, resource_desc(resource_type::surface, 512, 256, 1, 1, format::d24_unorm_s8_uint, 1, memory_heap::gpu_only, U(0x30)), nullptr, U(0x30), { 0x7000 });
		ev_view(dev, { 0x7000 }, U(0x30), vd, { 0x7001 });
		ev_init(dev, resource_desc(resource_type::texture_2d, 1920, 1080, 1, 1, format::b8g8r8a8_unorm, 1, memory_heap::gpu_only, U(0x4)), nullptr, U(0x4), { 0x9000 });
		ev_init(dev, resource_desc(resource_type::texture_2d, 256, 256, 1, 1, format::intz, 1, memory_heap::gpu_only, U(0xF0)), nullptr, U(0x30), { 0x8000 });
		ev_destroy(dev, { 0x8000 });
		set_fake("depth_srv", 0x5000);
		// the renderer's camera: MasterRA [0xE165AC] +0x58 -> camera node, +0x138 near 0.05, +0x13C far 1000 (the game's defaults)
		const uint32_t keep_mra = at<uint32_t>(0x00E165AC);
		const uintptr_t mra = heap(0x220), camn = heap(0x200);
		at<uint32_t>(mra + 0x58) = (uint32_t)camn; at<float>(camn + 0x138) = 0.05f; at<float>(camn + 0x13C) = 1000.0f;
		at<uint32_t>(0x00E165AC) = (uint32_t)mra;
		const uintptr_t fake_native = heap(16);
		at<uint32_t>(fake_native) = (uint32_t)(uintptr_t)g_misc_fake_vt;
		set_fake("native", fake_native);
		// no runtime: the section says why
		rt_on(false);
		draw("", "", true);
		CHECK(drew("ReShade compatibility") && drew("(Run ReShade self-test) (disabled)") && drew("(the ReShade runtime is not available in this window)"),
			"without an effect runtime the button is disabled with the reason");
		rt_on(true);
		// the ABI guard: get_api() must answer 0x9000
		set_fake("api", 0x9001);
		log_mark();
		draw("Run ReShade self-test", "", true);
		CHECK(log_has("ReShade self-test: stopped, the ReShade API answered get_api() = 0x9001 (expected 0x9000 = d3d9).") && !get_event((uint32_t)reshade::addon_event::draw),
			"get_api() != 0x9000: stopped before anything else (logged), no per-frame event registered");
		set_fake("api", 0x9000);
		// the run, with the three session boxes
		log_mark();
		draw("Also sample the depth buffer (experimental: draws one tiny 16x16 pass for one frame)|Also time techniques on the GPU (experimental)|"
			"Also save one test screenshot (writes one image into ReShade's screenshot folder)", "", true);
		draw("Run ReShade self-test", "", true);
		CHECK(log_has("ReShade self-test: started (120 frames; depth sample on, GPU timing on, test screenshot on).") &&
			log_has("ReShade self-test: per-frame events registered") && fake_counts(1) == 1, "started (logged); one test screenshot asked of ReShade");
		typedef void (*Bind_t)(reshade::api::command_list *, uint32_t, const reshade::api::resource_view *, reshade::api::resource_view);
		typedef bool (*Clear_t)(reshade::api::command_list *, reshade::api::resource_view, const float *, const uint8_t *, uint32_t, const reshade::api::rect *);
		typedef bool (*Draw_e)(reshade::api::command_list *, uint32_t, uint32_t, uint32_t, uint32_t);
		typedef bool (*DrawIx_e)(reshade::api::command_list *, uint32_t, uint32_t, uint32_t, int32_t, uint32_t);
		typedef void (*Fx_t)(reshade::api::effect_runtime *, reshade::api::command_list *, reshade::api::resource_view, reshade::api::resource_view);
		typedef void (*Tech_t)(reshade::api::effect_runtime *, reshade::api::effect_technique, reshade::api::command_list *, reshade::api::resource_view,
			reshade::api::resource_view);
		auto ev_bind = (Bind_t)get_event((uint32_t)reshade::addon_event::bind_render_targets_and_depth_stencil);
		auto ev_clear = (Clear_t)get_event((uint32_t)reshade::addon_event::clear_depth_stencil_view);
		auto ev_draw = (Draw_e)get_event((uint32_t)reshade::addon_event::draw);
		auto ev_drawix = (DrawIx_e)get_event((uint32_t)reshade::addon_event::draw_indexed);
		auto ev_begin = (Fx_t)get_event((uint32_t)reshade::addon_event::reshade_begin_effects);
		auto ev_finish = (Fx_t)get_event((uint32_t)reshade::addon_event::reshade_finish_effects);
		auto ev_tech = (Tech_t)get_event((uint32_t)reshade::addon_event::reshade_render_technique);
		CHECK(ev_bind && ev_clear && ev_draw && ev_drawix && ev_begin && ev_finish && ev_tech, "the per-frame events are registered now");
		const reshade::api::resource_view rtv = { 0x9001 };
		const float one = 1.0f;
		const uint8_t zero8 = 0;
		bool skipped = false;
		auto game_frame = [&]() {
			ev_bind(cmd, 1, &rtv, { 0x5001 });
			skipped |= ev_clear(cmd, { 0x5001 }, &one, &zero8, 0, nullptr);
			for (int i = 0; i < 100; ++i) skipped |= ev_draw(cmd, 30, 1, 0, 0);
			ev_bind(cmd, 1, &rtv, { 0x6001 });
			for (int i = 0; i < 10; ++i) skipped |= ev_drawix(cmd, 60, 2, 0, 0, 0);
			ev_bind(cmd, 1, &rtv, { 0 });
			for (int i = 0; i < 5; ++i) skipped |= ev_draw(cmd, 4, 1, 0, 0);
			present(queue, nullptr, nullptr, nullptr, 0, nullptr);
			ev_begin(rtp, cmd, rtv, rtv);
			ev_tech(rtp, { 0x111 }, cmd, rtv, rtv);
			ev_finish(rtp, cmd, rtv, rtv);
		};
		for (int i = 0; i < 119; ++i) game_frame();
		draw("", "", true);
		CHECK(drew("Self-test: running (120 frames, depth sample, GPU timing, test screenshot)...") && drew("(Run ReShade self-test) (disabled)"),
			"while it runs: status, the button disabled");
		game_frame();
		CHECK(!skipped && log_has("ReShade self-test: depth sample not taken: device: the vtable is in host.exe, not d3d9.dll."),
			"no draw or clear was skipped; the depth sample's rule V refused a native device whose vtable is not in d3d9.dll (frame 60, logged)");
		log_mark();
		draw("", "", true); // the overlay frame that builds the report (needs the runtime)
		bool done = false;
		for (int i = 0; i < 200 && !done; ++i) { Sleep(10); frame(1); done = log_has("ReShade self-test: wrote "); }
		CHECK(done && log_has(".txt (") && log_has("Depth: bound (1920x1080 INTZ, 100 draws/frame). Effects: 2 techniques (1 on), 0 failed to compile. Input: not run."),
			"report written by the worker thread; one log line with depth, effects and input");
		std::string rf;
		{
			WIN32_FIND_DATAA fd;
			std::string best;
			HANDLE h = FindFirstFileA("watchmen_menu_reports\\reshade_selftest_*.txt", &fd);
			if (h != INVALID_HANDLE_VALUE)
			{
				do if (std::string(fd.cFileName) > best) best = fd.cFileName; while (FindNextFileA(h, &fd));
				FindClose(h);
			}
			const std::vector<uint8_t> d = read_file(("watchmen_menu_reports\\" + best).c_str());
			rf.assign(d.begin(), d.end());
		}
		auto has = [&](const char *s) { return rf.find(s) != std::string::npos; };
		CHECK(has("Watchmen Menu 0.2.0 - ReShade compatibility self-test") && has("Frames counted: 120") &&
			has("API: 0x9000 (d3d9), api_version 0x900, driver 0xF12E, vendor 0x10DE device 0x2860 \"Fake GPU (test stub)\"") &&
			has("Back buffer: 1920x1080, 1 buffer(s), current 0") && has("Native device: not read (the vtable is in host.exe, not d3d9.dll)") &&
			has("Effects: on; preset C:\\fake\\ReShadePreset.ini") && has("ReShade: 6.8.0."), "report: environment (ReShade version, API properties, back buffer, native device refused by rule V, preset)");
		CHECK(has("[INPUT] InputProcessing = 2") && has("[GENERAL] EffectSearchPaths = .\\reshade-shaders\\Shaders\\**") && has("[ADDON] DisabledAddons = (not set)") &&
			has("[SCREENSHOT] SavePath = .\\") && has("Generic Depth: enabled"), "report: ReShade.ini values through the config export");
		CHECK(has("RESHADE_DEPTH_LINEARIZATION_FAR_PLANE = 1000.0") && has("RESHADE_DEPTH_MULTIPLIER = (not defined: ReShade.fxh default)") &&
			has("Camera now: near 0.0500, far 1000.0 -> far/near 20000") &&
			has("Advice: RESHADE_DEPTH_LINEARIZATION_FAR_PLANE = far/near = 20000 for this camera (now 1000.0).") && !has("Advice: RESHADE_DEPTH_INPUT_IS_REVERSED"),
			"report: depth definitions; the camera's clip planes (MasterRA camera +0x138 / +0x13C) give the FAR_PLANE advice 20000 (the fixture has 1000)");
		CHECK(has("  SMAA.fx: SMAA (on)") && has("  DisplayDepth.fx: DisplayDepth\r\n") && has("Techniques: 2 in 2 effect files, 1 enabled.") &&
			has("Effect files found: 4; without techniques: 2: ") && has("Extra.fx") && has("Deep.fx"), "report: techniques by effect, the .fx files on disk without techniques");
		CHECK(has("== Compile and load errors (") && has("rsbase\\ReShade.log)") && has("Compiled: 32 ok, 0 with warnings, 0 FAILED") && has("Other errors: 0") &&
			has("Warnings: 2 (first 10):"), "report: the sample ReShade.log parsed (32 compiled, 0 failed)");
		CHECK(has("  res 0x00005000 texture_2d 1920x1080 INTZ (Generic Depth's INTZ replacement)  view 0x00005001  binds 1.0/f  clears 1.0/f (depth 1.0/f, last 1.0000)  "
			"draws 100/f  verts 3000/f  aspect ok") && has("  res 0x00006000 texture_2d 960x540 INTZ") && has("draws 10/f  verts 1200/f  aspect no") &&
			has("  res 0x00007000 surface 512x256 D24S8") && has("(512 wide or less: Generic Depth ignores it)") && !has("0x00009000") && !has("0x00008000") &&
			has("draws without a depth buffer: 5/f"), "report: the depth-stencil table per frame (render target and destroyed buffer not listed)");
		CHECK(has("DEPTH binding (effects): 0x00005000 = the 1920x1080 INTZ buffer above (variable DepthBufferTex)") && has("Verdict: depth bound"),
			"report: the DEPTH binding (sRGB bit masked) is the 1920x1080 buffer: depth bound");
		CHECK(has("Depth sample: missing (device: the vtable is in host.exe, not d3d9.dll)") && has("  SMAA.fx/SMAA ") && has("Effects total ") &&
			has("Timestamps: create_query_heap failed; frequency 1000000 Hz"), "report: depth sample refused, CPU time per technique, GPU timing without a query heap");
		CHECK(has("Capture 1920x1080: capture works (mean luma 128)") && has("ReShade saved ") && has("rsbase\\KapowMulti WatchmenMenuTest.png (0.2 MB)") &&
			has("Last result: not run"), "report: screenshot capture statistics, ReShade's test screenshot file, input not run");
		char fb[512] = "";
		CHECK(forbidden(fb, sizeof(fb)) == 0, "no ReShade API method returning a handle / struct was called (%s)", fb[0] ? fb : "none");
		draw("", "", true);
		CHECK(drew("Self-test: report written: ") && drew("Depth: bound (1920x1080 INTZ, 100 draws/frame)") && drew("Depth sample: missing (device: the vtable is in host.exe") &&
			drew("Effects: 32 compiled, 0 failed; 2 techniques, 1 enabled") && drew("Screenshot: capture works (mean luma 128)") && drew("(Run ReShade self-test)") &&
			!drew("(Run ReShade self-test) (disabled)"), "panel: coloured status lines; the button is back");
		draw("Copy summary##rstest", "", true);
		char clip[4096];
		clipf(clip, sizeof(clip));
		CHECK(strstr(clip, "Depth: bound (1920x1080 INTZ, 100 draws/frame)") && strstr(clip, "Input: not run"), "Copy summary: the summary block on the clipboard");
		// a second run with effects reloaded midway drops the technique sums
		auto ev_reload = (void (*)(reshade::api::effect_runtime *))get_event((uint32_t)reshade::addon_event::reshade_reloaded_effects);
		draw("", "Also sample the depth buffer (experimental: draws one tiny 16x16 pass for one frame)|Also time techniques on the GPU (experimental)|"
			"Also save one test screenshot (writes one image into ReShade's screenshot folder)", true);
		log_mark();
		draw("Run ReShade self-test", "", true);
		for (int i = 0; i < 120; ++i) { game_frame(); if (i == 50) ev_reload(rtp); }
		draw("", "", true);
		done = false;
		for (int i = 0; i < 200 && !done; ++i) { Sleep(10); frame(1); done = log_has("ReShade self-test: wrote "); }
		{
			WIN32_FIND_DATAA fd;
			std::string best;
			HANDLE h = FindFirstFileA("watchmen_menu_reports\\reshade_selftest_*.txt", &fd);
			int nfiles = 0;
			if (h != INVALID_HANDLE_VALUE)
			{
				do { ++nfiles; if (std::string(fd.cFileName) > best) best = fd.cFileName; } while (FindNextFileA(h, &fd));
				FindClose(h);
			}
			const std::vector<uint8_t> d = read_file(("watchmen_menu_reports\\" + best).c_str());
			rf.assign(d.begin(), d.end());
			CHECK(done && nfiles == 2 && has("The effects were reloaded during the test: the technique handles changed, the sums were dropped.") &&
				has("== Depth sample (experimental)\r\nNot run (the experimental box was off).") && has("== GPU time per technique (experimental)\r\nNot run"),
				"second run (boxes off): a second file; a reload midway drops the technique sums; the experimental parts say 'not run'");
		}
		at<uint32_t>(0x00E165AC) = keep_mra;
	}

	printf("  -- input test: ReShade's key state against the game's DirectInput keyboard bytes\n");
	{
		const uint32_t keep_kb = at<uint32_t>(game::kKeyboardObj);
		const uintptr_t kb = heap(0x120);
		at<uint32_t>(kb) = (uint32_t)game::kKeyboardVtbl;
		at<uint32_t>(game::kKeyboardObj) = (uint32_t)kb;
		set_fake("keyW", 1);
		auto run_input = [&]() {
			log_mark();
			draw("Input test: hold W for 3 seconds", "", true);
			for (int i = 0; i < 180; ++i) draw("", "", true);
		};
		run_input();
		CHECK(log_has("Input test: blocked (W seen by ReShade 180 frames, by the game 0).") && drew("Input: blocked"), "W held, the game's byte stays 0: blocked (logged, panel)");
		at<uint8_t>(kb + 4 + 0x11) = 1;
		run_input();
		CHECK(log_has("Input test: NOT blocked: the game saw W in 180 of 180 frames (W seen by ReShade 180 frames, by the game 180)."), "the game's byte has W down: NOT blocked");
		at<uint32_t>(kb) = 0x12345678;
		run_input();
		CHECK(log_has("Input test: game keyboard not checked (W seen by ReShade in 180 of 180 frames)"), "another object at [0xD91D1C] (vtable differs): not checked");
		at<uint32_t>(kb) = (uint32_t)game::kKeyboardVtbl;
		at<uint8_t>(kb + 4 + 0x11) = 0;
		set_fake("keyW", 0);
		run_input();
		CHECK(log_has("Input test: no key seen (hold W while this window is open)"), "nothing held: no key seen");
		at<uint32_t>(game::kKeyboardObj) = keep_kb;
	}

	printf("  -- probe M2 (depth event timeline): 2 frames, read only\n");
	{
		auto *cmd = static_cast<reshade::api::command_list *>(get_fake("cmd"));
		auto *queue = get_fake("queue");
		typedef void (*Bind_t)(reshade::api::command_list *, uint32_t, const reshade::api::resource_view *, reshade::api::resource_view);
		typedef bool (*Clear_t)(reshade::api::command_list *, reshade::api::resource_view, const float *, const uint8_t *, uint32_t, const reshade::api::rect *);
		typedef bool (*Draw_e)(reshade::api::command_list *, uint32_t, uint32_t, uint32_t, uint32_t);
		auto ev_bind = (Bind_t)get_event((uint32_t)reshade::addon_event::bind_render_targets_and_depth_stencil);
		auto ev_clear = (Clear_t)get_event((uint32_t)reshade::addon_event::clear_depth_stencil_view);
		auto ev_draw = (Draw_e)get_event((uint32_t)reshade::addon_event::draw);
		const reshade::api::resource_view rtv = { 0x9001 };
		const float one = 1.0f;
		log_mark();
		tick("Record depth events for 2 frames##m2");
		for (int f = 0; f < 2; ++f)
		{
			ev_bind(cmd, 1, &rtv, { 0x5001 });
			ev_clear(cmd, { 0x5001 }, &one, nullptr, 0, nullptr);
			for (int i = 0; i < 100; ++i) ev_draw(cmd, 30, 1, 0, 0);
			ev_bind(cmd, 1, &rtv, { 0 });
			ev_draw(cmd, 6, 1, 0, 0);
			present(queue, nullptr, nullptr, nullptr, 0, nullptr);
		}
		const std::string pf = newest_probe("depth_timeline");
		CHECK(log_has("Probe depth_timeline: finished") && pf.compare(0, 44, "watchmen_menu 0.2.0 probe depth_timeline v1 ") == 0,
			"finished by itself after 2 frames (logged); file header");
		CHECK(pf.find("bind dsv=0x00005001 (1920x1080 INTZ) rt0=0x00009001 count 1") != std::string::npos &&
			pf.find("clear dsv=0x00005001 (1920x1080 INTZ) depth=1.000000 stencil=(none) 0 rects=0") != std::string::npos &&
			pf.find("draws 100 verts 3000 dsv=0x00005001 (1920x1080 INTZ)") != std::string::npos && pf.find("draws 1 verts 6 dsv=0x00000000") != std::string::npos &&
			pf.find("present (end of frame 0)") != std::string::npos && pf.find("present (end of frame 1)") != std::string::npos &&
			pf.find("present (end of frame 2)") == std::string::npos, "ordered events: bind, clear, a draw burst per depth buffer, present; exactly 2 frames");
		CHECK(pf.find("  res 0x00005000 texture_2d 1920x1080 INTZ samples 1 usage 0xF0") != std::string::npos && pf.find("0x00008000") == std::string::npos &&
			pf.find("  view 0x00005001 -> res 0x00005000") != std::string::npos, "the depth-stencil table (the destroyed buffer gone)");
		draw("", "", true);
		CHECK(drew("[ ] Record depth events for 2 frames##m2") && drew("Probe depth_timeline: wrote "), "the box unticked itself; the file named");
	}

	printf("  -- Send logs copies the self-test reports and the probe files; Switch everything off\n");
	{
		const int n0 = count_reports();
		log_mark();
		draw("Send logs (make a report folder)", "", true);
		bool done = false;
		for (int i = 0; i < 1200 && !done; ++i) { Sleep(50); frame(1); done = log_has("| INFO  | Report saved: "); }
		const std::string rf = newest_report();
		WIN32_FIND_DATAA fd;
		int ns = 0;
		HANDLE h = FindFirstFileA(("watchmen_menu_reports\\" + rf + "\\reshade_selftest\\reshade_selftest_*.txt").c_str(), &fd);
		if (h != INVALID_HANDLE_VALUE) { do ++ns; while (FindNextFileA(h, &fd)); FindClose(h); }
		const std::string t = report_file(rf, "REPORT.txt");
		CHECK(done && count_reports() == n0 + 1 && ns == 2 && t.find("Sound: feature ok;") != std::string::npos &&
			t.find("ReShade self-test: runs 2") != std::string::npos, "report folder: reshade_selftest\\ with the 2 reports; REPORT.txt has the misc lines");
		h = FindFirstFileA(("watchmen_menu_reports\\" + rf + "\\probes\\audio_*.log").c_str(), &fd);
		CHECK(h != INVALID_HANDLE_VALUE, "probe M1's file copied into probes\\");
		if (h != INVALID_HANDLE_VALUE) FindClose(h);
		draw("Also sample the depth buffer (experimental: draws one tiny 16x16 pass for one frame)|Also time techniques on the GPU (experimental)|Effects off##snd", "", true);
		frame(1); update(); frame(1);
		log_mark();
		draw("Switch everything off", "", true); frame(1); update(); frame(1);
		draw("", "", true);
		CHECK(drew("[ ] Also sample the depth buffer (experimental: draws one tiny 16x16 pass for one frame)") && drew("[ ] Also time techniques on the GPU (experimental)") &&
			drew("[ ] Effects off##snd") && at<float>(mem(sc) + 0x94) == 1.0f && log_has("Sound and ReShade test: every box off"),
			"Switch everything off: the experimental boxes and the sound boxes off, effects back to 1.0 (logged)");
	}
	// back to what the later tests expect
	rt_on(false);
	fk_sbh_profile = nullptr;
	at<uint32_t>(game::kSoundLib) = keep_sl;
	at<uint32_t>(mem(gsc) + 0x0C) = keep_gsc_ss; at<uint32_t>(mem(gsc) + 0x10) = keep_gsc_dirty;
	sbh_calls.clear();
	frame(2);
	// the overlays group leaves the engine log on for the unload test below ('Switch everything off' above turned it off)
	tick("Capture engine messages (re-enables 212 compiled-out prints; experimental)");
}
