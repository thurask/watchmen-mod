// host_ai_fakes.inc - 0.2.0-preview6 ai_heroes group: fake code at the four new patch sites (Enemy.command_react_to_attack,
// the two SessionLogCtrl sinks, AchievementPart2Ctrl.command_enemy_thrown) and at StructType_New / StructType_Destroy, each with its
// real 16-byte signature (plus the bytes that complete the cut instruction) followed by a stand-in that counts; and the fake game's
// answers to the group's engine commands (fk_sbh_profile). Included by host.cpp after host_phys_fakes.inc; NOT the game.
extern "C" {
volatile int fk_react_body, fk_fin_body, fk_combo_body, fk_throw_body, fk_snew_calls, fk_sdel_calls;
struct AiStructLog { int kind; uint32_t type, slot_ptr, handle; };
std::vector<AiStructLog> *fk_ai_slog;
// StructType_New stand-in (__thiscall(type, uint32_t *slot), ret 4): a handle with a 0x44-byte data block (like the real one)
void fake_snew_c(uint32_t type, uint32_t *slot)
{
	++fk_snew_calls;
	const uintptr_t h = heap(16), d = heap(0x44);
	at<uint32_t>(h + 4) = (uint32_t)d;
	*slot = (uint32_t)h;
	if (fk_ai_slog) fk_ai_slog->push_back({ 1, type, (uint32_t)(uintptr_t)slot, (uint32_t)h });
}
// StructType_Destroy stand-in: records the handle, clears the slot (the data stays readable for the checks)
void fake_sdel_c(uint32_t type, uint32_t *slot)
{
	++fk_sdel_calls;
	if (fk_ai_slog) fk_ai_slog->push_back({ 2, type, (uint32_t)(uintptr_t)slot, *slot });
	*slot = 0;
}
void fake_react_tail();
void fake_fin_tail();
void fake_combo_tail();
void fake_throw_tail();
void fake_snew_tail();
void fake_sdel_tail();
}
asm(".text\n"
	// Enemy.command_react_to_attack after 'push ebp; mov ebp,esp; sub esp,0x3C; mov eax,[g_self]; mov ecx,[eax+4]; push ebx; push esi'
	".globl _fake_react_tail\n_fake_react_tail:\n  incl _fk_react_body\n  popl %esi\n  popl %ebx\n  leave\n  ret\n"
	// finisher log after 'push ebp; mov ebp,esp; sub esp,0x20; mov eax,[g_self]; mov ecx,[eax+4]; mov edx,[0xE12DA0]'
	".globl _fake_fin_tail\n_fake_fin_tail:\n  incl _fk_fin_body\n  leave\n  ret\n"
	// combo log after 'push ebp; mov ebp,esp; sub esp,0x20; mov ecx,[ebp+8]; mov edx,[0xE12DA0]; push ebx'
	".globl _fake_combo_tail\n_fake_combo_tail:\n  incl _fk_combo_body\n  popl %ebx\n  leave\n  ret\n"
	// enemy thrown after 'push ebp; mov ebp,esp; push ecx; push ecx; mov ecx,[0xE1696C]; push ebx; mov ebx,[g_self]'
	".globl _fake_throw_tail\n_fake_throw_tail:\n  incl _fk_throw_body\n  popl %ebx\n  leave\n  ret\n"
	// StructType_New after 'push ebp; mov ebp,esp; push ecx x2; push ebx/esi/edi; mov esi,ecx; push 3; mov ecx,0xD8FCA8'
	".globl _fake_snew_tail\n_fake_snew_tail:\n"
	"  addl $4, %esp\n  pushl 8(%ebp)\n  pushl %esi\n  call _fake_snew_c\n  addl $8, %esp\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n  leave\n  ret $4\n"
	// StructType_Destroy after 'mov eax,[esp+4]; push ebx; xor ebx,ebx; cmp [eax],ebx; push esi; mov esi,ecx; je; push edi; xor edi,edi'
	".globl _fake_sdel_tail\n_fake_sdel_tail:\n"
	"  pushl %eax\n  pushl %esi\n  call _fake_sdel_c\n  addl $8, %esp\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n  ret $4\n");

static bool setup_fake_code_ai()
{
	put_sig(game::kSigEnemyReact); put_jmp(0x00721968, &fake_react_tail);
	put_sig(game::kSigLogFinisher);
	{
		static const uint8_t rest[4] = { 0xA0, 0x2D, 0xE1, 0x00 }; // completes 'mov edx,[0xE12DA0]'
		put(0x00818052, rest, 4);
	}
	put_jmp(0x00818056, &fake_fin_tail);
	put_sig(game::kSigLogCombo); put_jmp(0x00817AC6, &fake_combo_tail);
	put_sig(game::kSigAchThrown);
	at<uint8_t>(0x0059A893) = 0xE1; at<uint8_t>(0x0059A894) = 0x00; // completes 'mov ebx,[g_self]'
	put_jmp(0x0059A895, &fake_throw_tail);
	put_sig(game::kSigStructNew); at<uint8_t>(0x004ED774) = 0x00; put_jmp(0x004ED775, &fake_snew_tail);
	put_sig(game::kSigStructDestroy); at<uint8_t>(0x004ED71E) = 0xFF; put_jmp(0x004ED71F, &fake_sdel_tail);
	{
		static const uint8_t empty[5] = { 0x5E, 0x5B, 0xC2, 0x04, 0x00 }; // the 'slot is 0' path: pop esi; pop ebx; ret 4
		put(0x004ED75F, empty, 5);
	}
	return protect(0x00721000, 0x00722000, PAGE_EXECUTE_READ) && protect(0x00817000, 0x00819000, PAGE_EXECUTE_READ) &&
		protect(0x0059A000, 0x0059B000, PAGE_EXECUTE_READ) && protect(0x004ED000, 0x004EE000, PAGE_EXECUTE_READ);
}

// the fake game's answers to the ai_heroes group's commands (set as fk_sbh_profile by host_ai.inc)
struct AiGd { uint32_t self, handle; float damage; uint32_t inflictor; };
static std::vector<AiGd> g_ai_gd;
static uintptr_t g_ai_ctrl[2] = { 0, 0 };
static uint32_t g_ai_act_refuse_hero = 0;     // command_activate_player_ctrl with this hero answers 0
static bool g_ai_pickup_refuse = false;       // build 8 (B11): command_do_actual_pickup answers 0
static bool g_ai_drop_empty = false;          // command_force_drop_weapon is handled but hands back no weapon (the carrier unarmed)
// 0.2.0-preview26: command_set_weapon(type): the character gets this weapon; the type and the priority model it saw are noted
static uint32_t g_ai_sw_new = 0;
static int32_t g_ai_sw_type = -9, g_ai_sw_prio = -9;
static int ai_sbh(uint32_t self, uint32_t hash, void *args)
{
	uint32_t *a = static_cast<uint32_t *>(args);
	if (hash == game::kHashDoActualPickup && g_ai_pickup_refuse)
		return 0;
	if (hash == game::kHashGiveDamage && a)
	{
		const uintptr_t d = at<uint32_t>((uintptr_t)a[1] + 4);
		g_ai_gd.push_back({ self, a[1], at<float>(d + game::kDS_Damage), at<uint32_t>(d + game::kDS_Inflictor) });
		at<float>(mem(self) + 0x64) = 0.0f; // DecreaseHealth: dead
		return 1;
	}
	if (hash == game::kHashPmReset) // command_reset(0): every control deactivated (_iplayerid -1); m_eplayerctrl is not cleared by the game
	{
		for (uintptr_t c : g_ai_ctrl)
			if (c) at<int32_t>(mem(c) + game::kPC_PlayerId) = -1;
		return 1;
	}
	if (hash == game::kHashActivateCtrl && a)
	{
		if (a[2] == g_ai_act_refuse_hero)
			return 0;
		at<uint32_t>(mem((uintptr_t)a[2]) + 0x88) = self;     // StateActive: hero.m_eplayerctrl = ctrl
		at<uint32_t>(mem(self) + game::kPC_Character) = a[2];
		at<int32_t>(mem(self) + game::kPC_PlayerId) = self == g_ai_ctrl[0] ? 0 : 1;
		return 1;
	}
	if (hash == game::kHashSetWeapon && a)
	{
		g_ai_sw_type = (int32_t)a[0];
		g_ai_sw_prio = at<int32_t>(mem(self) + game::kCR_PriorityWeaponModel);
		at<int32_t>(mem(self) + game::kCR_WeaponType) = (int32_t)a[0];
		if (g_ai_sw_new)
			at<uint32_t>(mem(self) + game::kCR_Weapon) = g_ai_sw_new;
		return 1;
	}
	if (hash == game::kHashForceDropWeapon && a)
	{
		a[0] = g_ai_drop_empty ? 0 : at<uint32_t>(mem(self) + game::kCR_Weapon);
		at<uint32_t>(mem(self) + game::kCR_Weapon) = 0;
		return 1;
	}
	if (hash == game::kHashSetPause && a)
	{
		// build 9: like BehaviorHandler.command_set_pause 0x618f33: the active root behaviour's enabled = !tPause
		const uint32_t root = at<uint32_t>(mem(self) + game::kBH_ActiveRoot);
		if (root)
			at<uint8_t>(root + game::kNode_Enabled) = a[0] ? 0 : 1;
		return 1;
	}
	if (hash == game::kHashSetPause || hash == game::kHashSetMovement || hash == game::kHashForceAnim || hash == game::kHashDoActualPickup)
		return 1;
	return 2;
}
