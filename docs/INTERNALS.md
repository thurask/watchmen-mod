# Watchmen Menu 0.2.0 — how it works

- **Combat hook:** a 5-byte jump at the start of CharacterRoot.DecreaseHealth (0x695632), the one function every
  health loss goes through. The add-on scales the damage argument for that one call (by victim: you, the AI partner,
  an enemy or a boss) and puts it back afterwards; the game's own protections (invulnerable, min health, the
  Underboss's floor) still apply. Installed the first time a combat option leaves its default, restored on unload.
- **Stats hook:** a 6-byte jump at the single exit of the same function (0x696203). It only reads: victim, health
  before and after, attacker, attack id. Installed the first time the stats box is ticked.
- **Checkpoint select:** writes the checkpoint id and the three fields the game's own "load scene" command writes
  (pending scene last); the game then loads as for its own restart.
- **Teleport / quick jump:** the SceneNode::Update pointer in the game's table (0x9FD310) points to the add-on,
  which runs the game's update and then sends the game's own teleport command (the one checkpoint restores use).
- **Profile:** the game's profile state is read from its own objects (GameStateCtrl, PlatformCtrl: "has the
  profile been read", "is a save or load running"; LevelProgressState: your progress). Backups and restores are plain
  file copies made with the temp + flush + rename rule, only while no save or load is running, inside one frame. The start-up and "Back up profile now" backups read the two files in that frame and hand the bytes to an
  add-on worker thread, which makes the duplicate check, the folder and the second-location copy; the profile job stays
  busy until it is done. The backups made just before a restore or an editor Apply stay in the frame. The
  editor changes the game's progress lists in memory only through the game's own list functions (clear / add) and
  in-place values, then sends the game's own `command_save(1)` right after the game's update, through the same table
  pointer the teleport uses; restore at the main menu sends `command_load(0)` / `command_load(1)` the same way. The
  `.kpw` reader refuses anything malformed (the game's loader does not check), and the editor is allowed only when your
  current file comes out byte-identical after reading and writing it again.
- **Send logs:** the button queues the job like every other button; on the game's thread the add-on writes
  the STATUS line and a text snapshot of its own state (options, patches, counters: values it already holds), reads
  `watchmen_menu.ini` and, right after checking that the game is not saving or loading the profile, the two `.kpw`
  files (KB each; the add-on writes these files only on this thread, and the game cannot start a save while the
  add-on's callback runs), then starts one background thread (low CPU and disk priority) that does all other file work
  (copies with shared read, free-space checks, SHA-256, `REPORT.txt`) and never touches game memory. The panel polls
  that thread's result each frame.
- **Camera:** the game draws the camera held by its SceneNode (+0x294) right after SceneNode::Update returns
  (read from code). The add-on's post-update hook (the teleport's) calls the game's own camera functions there
  (SetWorldPos, SetWorldOrient, Camera::SetFOVVertical, Camera::SetNearClip; each compared byte for byte at start-up) on
  that camera, and before the next update puts back the values the game had set, so the game's own logic (fight camera,
  AI view checks, stick direction) always sees its own camera. Photo mode holds the player and hides HUD / subtitles with
  the game's own commands (PlayerManager lock_all_players / disable_HUDs / disable_subs and their twins) and a key no game
  code uses (the PlayerLib object). Characters are hidden with the game's render-only Node::SetVisible. First person
  asks the game for the head-bone position (CharacterVisual.command_get_bone_worldpos_controlled). Shake / recoil /
  roll, the finisher switch and the camera distances are plain values written between two game updates. No code byte
  is patched for any of it.
- **Overlays:** the render object [0xE165AC] keeps this frame's view (+0x180), projection (+0x140, a
  left-handed perspective built by 0x42BB74) and view x projection (+0x1C0) (read from code: the per-camera setup
  0x560CBA). 'present' reads them once, checks them, and builds a list of bars, labels and numbers in screen coordinates;
  the ReShade overlay callbacks only draw that list into ImGui's background draw list (no game memory is read there).
  Damage numbers come from fixed records the DecreaseHealth exit hook puts into a ring. The engine log changes the rel32
  of compiled-out print calls (E8 -> the empty function 0x48D561) to an assembly thunk that saves every register, the
  flags and the FPU / SSE state, then formats the message with the add-on's own printf subset.
- **Physics:** a character reaches its PhysX bodies through its capsule node and its visual (CollisionNode
  +0x154 -> ArticulatedBody, whose body list holds RigidBody objects; each has its NxActor at +0xC8 and the actor's
  userData points back; read from code). The add-on calls the actor's and the scene's own functions through their
  function tables (setGlobalPosition, setLinearVelocity, addForce, wakeUp, raise / clear / readBodyFlag,
  raycastClosestShape, checkOverlapCapsule ...) only right after the game's update, only when the scene says it is
  writable, only after five checks of each body (class, motion type, the actor / body back-links, the function table of
  the known build) and body functions only on actors that have a body (on others PhysX 2.8.1.6 would stop the game).
  Bring enemies sends the game's own command_teleport at the same moment. Keep ragdolls changes three instructions of
  the dead-body countdown (two jumps and one subtraction become no-ops) and keep bodies one jump in the area switch-off,
  each checked byte for byte first and put back the same way.
- **AI and heroes:** practice and dance send the game's own commands right after the game's update:
  CharacterRoot.command_set_movement and BehaviorHandler.command_set_pause (the order of the game's own force-move
  trigger; before the pause the add-on reads the active root behaviour's own enabled byte, Node +0x54 of
  BehaviorHandler members +0x0C, and an enemy found already paused gets no set_pause(0) on release; the 2 s re-pause reads that byte first and,
  if the game switched the AI back on, the release sends set_pause(0) after all), AnimationCtrl.command_force_anim_always with the state id
  (the cage dances 64 .. 66 join class 10's list only when d3_dances_loaded(): the validated manifest says
  dance_states=64,65,66 and the newest Bordello header open came from the add-on's pair; and the running scene is 9; the
  fidgets 90 .. 115 likewise with fidget_states=90-115; the random choices -3 / -4 / -5 keep per tracked enemy its pick, a seen flag
  and the pick time: a new ai::random_pick when the pick was seen as the current state id (ov_anim) and is no longer, or after
  random_hold_ms). The react gate is a 6-byte jump at the start of
  Enemy.command_react_to_attack (0x721958) to the add-on, which returns early for a dummy and otherwise runs the stolen
  bytes and jumps back. Clear room repeats CharacterSpawner.Kill: StructType_New, a CharacterDamageStruct with 100000
  damage, CharacterRoot.command_give_damage, StructType_Destroy. Hero speed writes AnimationCtrlWM +0x10C
  (m_ncharacterspecificspeedfactor), which the animation update multiplies into the play rate. Swap sends
  PlayerManager.command_reset(0) and PlayerCtrl.command_activate_player_ctrl(0, 0, hero) like the game's level start,
  then clears the old hero's player-control link. Weapons send force_drop_weapon and the weapon's do_actual_pickup as
  the disarm move does. Spawn: 'present' lists, once a second, the WeaponBase members of every living enemy's def
  collections (CharacterDef members +0x1C one hand / +0x20 two hands, CharacterModelCollection list(entity) at members +0); the
  phase sends CharacterRoot.command_set_weapon 0xDB10269E (type) to the nearest carrier with members +0x1C (m_ipriorityweaponmodel)
  = the template's WeaponBase members +0x18 for the call, then the take steps; the carrier's _iweapontype +0x190 is restored. Skip scenes sets TriggerActionCamera._tskipable on the scene that locks the player. The three
  counting hooks are 5 / 6-byte jumps at the start of SessionLogCtrl's finishing-move / combo log functions and
  AchievementPart2Ctrl.command_enemy_thrown; every patched site is checked byte for byte first and put back at unload.
- **Settings / hotkeys:** a plain text file written atomically; keys read with GetAsyncKeyState. The crash guard
  does not rely on the add-on being unloaded (this game never unloads it): it marks the options as fine once a level
  has run normally for 60 s with them.
- **Crash and hang logger (crash.cpp):** a vectored exception handler (registered last, so every other handler
  sees the exception first) logs the fatal codes outside ntdll / kernel32 / kernelbase as "CRASH?", at most four per session;
  the unhandled-exception filter (chained to the previous one) logs "CRASH". Both write straight to the log handle (no lock),
  name the faulting module+offset with GetModuleHandleEx, list up to 10 stack values that point into a module's executable
  pages, and return "continue search". The line is written first; only the last-chance filter then writes a minidump
  (MiniDumpWriteDump, resolved from System32's dbghelp.dll once in AddonInit, never in a handler) and a second line with the
  result. EXCEPTION_STACK_OVERFLOW gets a fixed-text line built without printf or module lookups. The "add-on step" is a
  marker per thread (`g_wm_phases`, 8 slots of thread id + text, claimed on first use) set around each group of the
  scene-update hook, in the knockback hook and in 'present'. The hang watchdog is a thread that wakes every second; when
  'present' has not run for 20 s it suspends the game thread, reads its context and stack, resumes it, then resolves module
  names (after the resume, because the game thread may hold the loader lock). The game's WaitMessage return 0x45D47D near the
  top of the stack, or a first non-system caller in user32.dll / binkw32.dll, is an INFO line; otherwise the HANG? line goes
  out first, then a MiniDumpNormal | ThreadInfo dump. Skipped entirely at the main menu (g_at_menu) and after ReShade's
  destroy_swapchain (resize false) / destroy_device until the next 'present'. scene_update_hook is a second heartbeat (the
  line says whether the update still runs). AddonUninit signals the watchdog's own event and does not wait; the thread closes
  the event. The game thread's handle from OpenThread is never closed while the add-on runs.
- **Trampoline page:** the shared 4 KB page of the hook trampolines is PAGE_EXECUTE_READ except while an install
  writes into it (tramp_page opens it read-write-execute, tramp_seal flushes and closes it); it stays executable because other
  trampolines on it can be running.
- **Corpse visuals:** a node's transform (entity + 0x58) keeps its parent's transform at +0x40 (entity + 0x98) and
  its local row at +0x4C (Transform::SetWorldPos 0x47E785 / 0x47DA30, read from the exe). "Bring bodies" walks a visual's parent
  chain (up to 16 steps) and moves it separately only when the chain does not reach the corpse's root.
- **Corpse records:** the corpse manager (every 6th post-update call while "Keep dead bodies as ragdolls" is on) takes,
  the first time it sees a dead enemy and while scene 0 is idle, the root's and the visual's world position minus the centroid
  of the ragdoll's bodies (retried for 1 s while a body is still kinematic). Bring / Stack set the root and the visual to the
  moved centroid plus those offsets (Transform::SetWorldPos); without a record the same offset, or under the body
  when more than 2 m away. One "new body" line when a body is first seen (list, placeholder flag, physics bodies) and one
  when it leaves the game's lists or stops being a dead enemy, through the physics group's event ring (logged in 'present').
- **Sweep guard:** pre-hook on CharacterRootLogic.command_sweep_target_detected 0x6879ED (6 stolen bytes
  'push ebp; mov ebp,esp; sub esp,0x10', trampoline at page +224). It reads the target ([args+0]) and the chain the handler
  reads unchecked (members +0x144, +0x10, +0x1C, +0x10, then +0x9C) through the hook cache; any link missing or unreadable:
  return 0 before the handler (the handler's own "skip" exit writes nothing either). Counters only. The corpse manager's
  CharacterLodCtrl.command_unregister_enemy and event 207 wait for 3 s after first sight and every ragdoll body dynamic
  (pg_rag_bodies status 0; 10 s at most; PhysX read only with scene 0 idle). In the same step, once per body,
  SendByHash(m_eaibrain = members +0x0C, 0x0D645E53 CharacterAIBrain.command_deactivate, NULL) when the brain derives
  CharacterAIBrain (0xE16C14), as DeleteCharacterRootFragment 0x67625B does. Each step then reads, read only, every kept body's
  brain +0x58 (Kaim entity) +0x98 bit 0 (in the AI world) and every living enemy's Kaim entity +0x64 (profile manager, 0 = no
  slot); 16 kept bodies whose deactivate did not take (still in the world 2 s after the send) set a flag that 'present' turns into pg_pr_uninstall for 35 s, then pg_pr_install. Before the
  deactivate, Entity_SetPropertyByHash 0x510737 (thiscall (brain, 0x2708ACBA enabled, &int32 0, 0), ret 0xC) as
  CharacterRoot.DisableSubSystems 0x6763E7 orders it, so AIBrainNode vfunc 26 0x484BFC cannot re-add the entity on a later
  enable change. At first sight each body is asked command_is_in_state_dead (0x83FE2A87, args[0]), read only: counted
  (notdead) and named in the "new body" line. At 24, 26, ... 48 kept bodies pg_vis_probe logs, from its own buffer, the AI world's
  entity count (Kaim entity +0x28 world: +0x10 MaxEntity, [+0x14]+0x14 count), the profile pool ([+0x64]+0x08: +0x14 used, +0x18
  capacity), per hero SendByHash(brain, 0x054ABF87 command_get_all_targets_no_exception) = its targetable enemies, and per living
  enemy AIBrainNode +0x54 / +0x40 bit 0 / +0x8C faction and Kaim entity +0x98 bit 0 / +0x64 / +0x6C. Bring / stack sort the corpses
  farthest first, the kick scan nearest first (phys::sort_by_key on the node position). Right after the deactivate, when
  [0xE13878] (AIWorldNode) is set and brain +0x58 is non-zero, the step calls 0x483DE4 (thiscall ecx = brain, no arguments, plain
  ret; the brain destructor's own release: 0x483C2A if +0x134, 0x483935(entity) with ecx = [0xE13878] = world remove and push back to
  the stock at +0xDC / +0xE0, then +0x58 = +0x5C = 0). Holding = brain +0x58 non-zero; the stock count is [0xE13878]+0xE0 & 0xFFFFFF.
- **Physics gun turning:** 'present' queues yaw / pitch / roll / distance under g_pg_lock (pg_gun_turn: photo-mode input
  with the middle button, buttons, hotkeys); the hook builds one world rotation from the camera's forward / right / up (columns of the
  view matrix; signs from the camera vectors, phys::gun_turn_quat). Live: the target orientation of the heaviest held body (NxActor
  getGlobalOrientationQuat 0x30) is steered by angular velocity (phys::gun_turn_rate) and every body gets u + w x r. Frozen: positions
  turned about the centroid and setGlobalOrientationQuat (0x20) with r * q. Both slots are in the start-up layout check (26 slots).
- **Outfit log:** the call at 0x69CF11 in CharacterVisual.command_set_override_model (call 0x4B5FF7, the outfit copy:
  thiscall, ecx = the visual, [esp+4] = &member, ret 4) is retargeted to a __fastcall stand-in (rel32 only; signature 16 bytes at
  0x69CF07). It notes {visual, member} in a 64-entry ring and calls 0x4B5FF7 unchanged. 'present' keeps the last 128 visual ->
  member pairs (the NPC overlay's outfit name) and, with the box, logs the member's name, HeadCtrl +0xE8, the visual's
  modelNames and +0x1DC / +0x1E0 description. Installed the first time the box or NPC info is on; kept until unload.
- **Idle mood warning:** the hooks' re-zero counts (SetAggressive and SetAIState wake-ups set back to 0) are read when
  "ignore you" goes on and off; a difference is logged and shown until the next level load.
- **Variant shuffle:** pre-hook on CharacterModelCollection.command_get_model 0x66CA15 (8 stolen bytes 'push ebp;
  mov ebp,esp; mov eax,[0xE12D9C]', trampoline at page +240). Gate closed, a request (args[1] != 0) or anything unreadable:
  the original. Otherwise it reads g_self's members: list(entity) +0x00 and list(integer) use counts +0x04 (slots from the
  list types' +0x30); every member must derive CharacterHeadModel (0xE168B4). It draws one of the least-used members
  (xorshift32), raises the counts of the tied members before it by 1 in place (write-checked), calls the original (which
  picks the drawn one and does count + 1 through the list's op 0xB) and lowers them again if the array did not move.
  command_decrease_model_ref finds members by name in the same collection, so nothing it relies on changes. Counters only.
  The same hook also runs (gate g_gm_hide) when the validated manifest lists dancer_members and "Allow enemies to wear
  dancer outfits" is off: members whose entity name (+0x20) starts "Dancer_" are left out of the draw and their counts raised by
  1000 for the duration of the original call (whose loop takes only counts below 1000), then lowered again; installed for this even
  without the shuffle.
- **First person heading:** the add-on's view yaw is the exploration camera's nYaw (state +0x18) itself: mode 2
  reads it, mode 1 steering and mode 2 with the raw mouse write nYaw = view yaw, in the post hook and again in the pre hook.
- **Physics gun in photo mode:** pg_level_why lets the gun through in photo mode and does not count photo mode's own
  player lock as a cutscene. photo_input turns left / right click edges into the gun's grab / throw requests. The aim is the
  MasterRA camera (the last drawn one). With the game's time multiplier at 0 (Freeze) the hold moves every held body by the
  same offset to the hold point (setGlobalPosition, velocities 0) instead of setting a velocity. The crosshair is drawn in
  draw_world (two white bars with a dark edge, ImGui background draw list); ov_present registers that path when photo mode and
  the gun are on, and draws the world overlays themselves while the menu is closed only when their box asks for it.
- **Mouse rows:** SettingsState +0x34 = the game's value x horizontal (both axes); the 0x763482 thunk multiplies the
  vertical axis by vertical / horizontal (x -1 inverted).
- **Mouse sensitivity:** InputCtrl's PC input state sends GameStateCtrl.command_get_modified_sensitivity every
  frame and multiplies the mouse delta x / -y by the result (SettingsState +0x34) before it becomes the virtual right
  stick. The add-on writes +0x34 = (game value for +0x30) x multiplier in 'present' and puts the game's value back when
  off; nothing is sent and +0x30 is never written. Vertical / invert: 'call mouse_y_thunk' at 0x763482 in place of the game's
  'fchs; fmul dword [ebp+8]'; the thunk is 'fchs; fmul dword [ebp+8]; fmul dword [g_mouse_y_mul]; ret' (ST0 only, ebp is the
  game's frame).
- **Raw mouse:** cam_game.cpp `rawm`: DirectInput8Create from System32's dinput8.dll, the system mouse with a
  hand-built 3-axis relative data format (DIMOUSESTATE), SetCooperativeLevel(game window, NONEXCLUSIVE | BACKGROUND),
  GetDeviceState once per 'present' while photo mode or first person reads input; DIERR_INPUTLOST / NOTACQUIRED re-acquire and
  drop that read. Released at AddonUninit.
- **Crash guard at the main menu:** frame.cpp writes clean_exit=1 (CleanMode::proven) on the first frame with game mode
  4 after 1 .. 3 when the current options ran in a level for any time.
- **AI partner:** 'present' publishes the AI partner entity (IsAIPartner and not a player) for the never-attack gates
  (na_refuse refuses that CharacterRoot before the enemy rule) and as the park target; the post-update phase pauses him exactly
  as practice pauses a dummy and re-checks his active root behaviour's enabled byte once a second.

- The cheats run when ReShade shows a frame, between two game updates, on the game's own thread. Passive, the rage / charge fallback and the armour box write plain numbers the game itself uses.
- **Rage / charge hooks:** the first tick of the main box patches six spots in the game's code:
  - the start of CharacterRoot.command_add_rage and command_add_electrify_power, the two script functions every rage / charge gain, drain and cost goes through (a jump to the add-on, which notes the meter, runs the original, and puts the old value back if it went down);
  - the four places in the animation event code where Nite Owl's grenade and armour costs are written directly (each write now goes through the add-on, which skips it if it would lower the charge; the comparison uses the float bit patterns with integer instructions, because the processor's floating-point stack belongs to the game at that moment; the build checks that no x87 code is there).
  - Same rules as the passive hooks: each spot is compared byte for byte first, all six or none, restored when the add-on unloads.
- **Never-attack hooks:** the first time "Enemies never attack" is chosen, four small spots are patched, all
  four or none, each compared byte for byte first: CombatOrchestrator.command_request_attack, AttackEnemy.command_may_attack,
  CharacterRoot.command_delayed_counter_attack and CharacterRootLogic.ExecuteAttack. For an eligible enemy each returns
  before the game's code runs, which is the same as a "no" the game already gives there; nothing in the game's memory is
  written. They stay until the add-on unloads and act only while the mode is chosen (not in the Tutorial level).
- **Knockback hook:** one spot at the start of CharacterRoot.command_give_damage. For an enemy hit by a hero
  it changes the push-back and the reaction pose in the hit's own data and puts them back right after the game used
  them; after a kill it raises the ragdoll speed the game has just written and adds a capped launch vector.
- **Passive hooks:** the first tick of "Enemies ignore you (idle)" patches three small spots in the game's code:
  - the start of CharacterRoot.SetAggressive and of the level trigger SetAIState (a jump to the add-on, which runs the original and then sets eligible enemies back to passive);
  - the one read of the mood in Enemy.Evaluate (it reads "passive" for eligible enemies).
  - Each spot is compared byte for byte first. All three are patched, or none. They are restored when the add-on unloads.
- **Dominatrix_3:** a 5-byte jump at the start of the game's file opener (FileBuffer, 0x440E45).
  - It swaps only the two Bordello block names for the full paths of the add-on's files. The game then opens and reads them itself.
  - The choice is made once, at the header open of each Bordello load. The level's stream reads always follow that choice, so header and stream never mix. The menu notices each level load (the game's "level load pending / running" state); if the game opens the Bordello header a second time within one load after it has already read streams, the header of the build those streams came from is kept.
  - The jump stays until the game exits, also when the add-on unloads: it is only switched off there, and then lets every file open through unchanged.
  - Before arming, the menu checks the files' sizes against the manifest. It also checks that the header and table of contents are complete, that the header and stream belong together, and that the Dominatrix_3 marker is there.
- **Eyelashes and the in-memory Bordello patch:** each swaps one pointer in a game table.
  - Eyelashes: while the box is ticked; the pointer goes back when unticked.
  - In-memory Bordello patch: from the first tick until the add-on unloads. While the box is unticked it changes nothing and only notes which Bordello blocks loaded, for the "Last Bordello load" line.
- **Skin check (read only):** from the character to the "visual" node that draws her (a member of her character script), its table of body-part skin choices, the skin sheets of `FemaleSkinBody_White.bmp`, and the copies the game draws with. It only reads, checks every address with Windows first, and calls no game function. It reads a texture's sheet list where the game keeps it (it checks the texture's type first) and also reads her stored skin description.
- **Soft eyelash edges:** three numbers in the generic lash sheet object: render type 0 → 1 ("standard with blending"), alpha threshold 95 → 13, two-sided off → on, which are Twilight Lady's values in the game data. The game reads all three every frame. The menu finds the sheet through what the active characters' faces are drawn with, checks that it is that exact sheet (its ID, its texture's path and its texture's sheet list), and only changes it if it holds exactly the original three values; it writes the originals back when switched off.
- **Safety:** the add-on pins itself in memory before the game can call into it. It checks game memory with Windows before the per-frame reads and writes; the in-game hooks only touch pointers the game itself has just handed them.
- **Source code, build script and offline tests:** the `source` folder (MinGW; no Microsoft tools needed). The add-on
  is about twenty source files (`src/*.cpp`, listed in `tools/sources.sh`) around one shared header (`src/wm_common.h`,
  which also documents the include order); the slider ranges and the settings file read one shared table of value
  ranges; `build.sh` compiles each file once, checks that every
  header compiles on its own, and links the release file from the same objects it checks. It first checks the
  third-party headers against `third_party/SOURCES.sha256` and writes the compiler / windres versions and the release
  file's sha256 to `build/BUILD_INFO.txt` (the same bytes need the same compiler: this build used
  i686-w64-mingw32-g++ (GCC) 13-win32 and GNU windres 2.41.90.20240122).
