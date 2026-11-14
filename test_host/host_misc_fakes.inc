// host_misc_fakes.inc - 0.2.0-preview6 misc group: the real 16-byte signatures of the sound toggles (SoundCtrl's three volume handlers, their
// registration pushes, the music handler's factor store, the SoundLib global use, SoundGroup.SetVolumeMSG) and of the game keyboard (factory
// store, state reader) at their real addresses. Only the bytes: the add-on never calls these (its SendByHash goes to the recorder, the
// handlers' effect is emulated by the misc block's fk_sbh_profile). Included by host.cpp after host_ai_fakes.inc; NOT the game.
static uint32_t g_misc_fake_vt[64]; // a "vtable" inside host.exe: the depth sample's rule V must refuse it (not d3d9.dll)
static bool setup_fake_code_misc()
{
	for (const game::Signature &sg : game::kSigSound) put_sig(sg);
	for (const game::Signature &sg : game::kSigKeyboard) put_sig(sg);
	for (const game::Signature &sg : game::kSigMouseSens) put_sig(sg); // build 11: mouse sensitivity, and the conversion's two f64 constants
	*reinterpret_cast<uint64_t *>(game::kMouseSensMul) = game::kMouseSensMulBits; // the exe's two f64 constants
	*reinterpret_cast<uint64_t *>(game::kMouseSensAdd) = game::kMouseSensAddBits;
	static const uint8_t kY[5] = { 0xD9, 0xE0, 0xD8, 0x4D, 0x08 }; // 0x763482 'fchs; fmul dword [ebp+8]' (the vertical patch site)
	memcpy(reinterpret_cast<void *>(game::kMouseYSite), kY, 5);
	return true;
}
