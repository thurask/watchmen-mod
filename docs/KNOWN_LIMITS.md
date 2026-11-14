# Watchmen Menu 0.2.0 — known limits

Evidence words: [measured] = seen in the game or in a file; [code] = read from the game's or the add-on's code; [offline] =
measured on the test host under Wine, not in the game; "not established" = not known.

## What has run in the game

The 0.2 features ran in the game during development on one PC (mostly the Bordello), on
`KapowMultiDEDRM.exe` with PhysXCore 2.8.1.58 from the installed PhysX System Software (the add-on's "unknown PhysX build"
path) and once on the Steam `KapowMulti.exe`. The 0.2.0 release binary itself has not run in the game; the last code changes
before it (the table of known exes, the 2 GB note, the "Allow variants Dominatrix_11 .. _20" box) ran offline only.

- **Used in the game without a reported problem** [measured]: invulnerability, infinite rage / charge, combat (one-hit
  kills), never attack, knockback pushes and flings, practice mode, teleports, camera, world overlays, hero swap, session
  stats, kept ragdolls and Bring enemies, the Dominatrix_3 loader with Bordello data of up to 20 outfit members, the outfit shuffle
  (12 members dealt out), the outfit log, the sweep guard and the finisher / combo counters.
- **Steam `KapowMulti.exe`** [measured]: after its SteamStub wrapper has run, its code is byte for byte
  `KapowMultiDEDRM.exe`'s (code CRC32 0xDC316EC5 and every signature, already when the add-on loads). One session of about
  8 minutes in the Bordello with the menu active: the features used worked. Not tried there yet: the Steam overlay, alt-tab,
  a level change, a reload of the add-on, quitting. Needs Steam running.
  - **2 GB of memory**: `KapowMulti.exe` is not large-address-aware (`KapowMultiDEDRM.exe` as produced by Steamless is), so the
    game has 2 GB of address space; the panel shows a yellow note. A ReShade screenshot (PrtSc) in the Bordello crashed the game
    once on it (an exception inside ReShade's own code); at the main menu it works on both exes. Running out of address space is
    the leading reading, not confirmed. Use the Steam screenshot key there, or `KapowMultiDEDRM.exe` for long, heavy sessions.
  - Once, on the first start of the Steam exe with the add-on, the game's CreateDevice failed (D3DERR_NOTAVAILABLE) and the
    game crashed. The crash was the add-on being unloaded while not pinned in memory (it is pinned at start-up now); the
    CreateDevice failure did not come back (cause not established).
- **Not run in the game yet**: everything in 0.2 that this file does not name as run. The 0.1.x parts have run in the game
  and are unchanged.

## Known problems and open questions

- **Ragdoll on every hit does nothing visible** [measured]: the hook rewrote the hit's damage pose to a knock-down pose on 13
  of 14 hits, yet no knock-down was seen. The pose field (+0x04) is read from disassembly, so the write lands where the game
  reads the pose; why the reaction stays a normal hit is not established (it may also depend on the stun value or the
  attack, not read yet). With one-hit kills the box adds nothing (every hit kills and ragdolls anyway).
- **Bring bodies with "writes on an unknown PhysX build" allowed** [measured]: once, 9 bodies (153 bone bodies) were moved
  into a line and then the game hung (no further log line). Another session moved 2 bodies 8 times without a problem. Where
  it hung is not established; the hang watchdog now writes a "HANG?" line and watchmen_menu_hang.dmp. Use that box with care
  until it is known.
- **Shuffle enemy outfits** [measured]: it shuffles whole outfits among the existing members; it does not make new
  combinations. Ticked inside a level, enemies already spawned keep their outfits (reload a checkpoint to redraw).
- **"Enemies ignore you (idle)" and scripted fights**: while it is on, the level's own wake-ups are turned back to idle, so a
  scripted fight that waits for its enemies to engage can stall; switching it off puts the mood back, and the panel warns
  when the level tried to wake enemies meanwhile (the count is characters set back, not wake-ups).
- **Bordello box: the Dominatrix_3 files change only at the main menu** [measured with 0.1.6]: a box change inside a level
  waits (yellow line) until the game is back at the main menu, in both directions. Why "replay chapter" never finished
  loading after a switch to the D3 files inside a level is not established; the rule avoids it.
- **Kept bodies and the AI pool** [code + data; measured]: every character with an active AI brain holds one of the level's
  34 Kynapse AICharacterProfile entries, and its brain one of the AI world's ready-made entities. A kept body gives both back
  when the add-on switches its brain node off and sends the deactivate, 3 s after first sight; in the game every entry was
  freed and enemies past 32 kept bodies can be hit [measured]. If the switch-off does not take for 16 kept bodies, the
  add-on hands StateDead back to the game for 35 s (bodies shut down by the game's rules). This prevents the stall, it does
  not cure it: an enemy that once missed an entry keeps none (the engine does not retry), so in a level that stalled before,
  restart the checkpoint. Why enemies without an entry could not be hit is not established.
- **Kept ragdolls and the attack sweep** [measured crash; code]: the game can tear a dead character down while its kept
  ragdoll is still in the world; an attack that touched it crashed in the game's sweep handler. The guard skips such targets
  (a hit on that body does nothing). That an early release of the body caused the teardown is inferred; the add-on releases
  3 s after death and only once the body is limp.
- **Bodies: outfit layers clipping after moves** [measured: after many "Bring" presses, kicking does not undo it; cause not
  established]: the game stops updating a character's own node once the ragdoll goes limp [measured]; what it decides from
  that node (level of detail, bounds, lights) was not read. Bring / Stack put the root node and the visual back to where they
  were against the bodies when the corpse manager first saw the body (needs "Keep dead bodies as ragdolls"); a 2 m guess is
  used only without that record. Whether this ends the clipping, and whether moving the node also moves anything else
  attached to it, is not established.
- **Knockback kill counters** [code + offline]: "kills" and "without the game's death fling" count only hits that pass
  through the knockback hook, which is installed the first time knockback leaves x1 or "Ragdoll on every hit" is ticked in a
  session (it then stays, also at x1). That a kill without the 3.5 death value means the game left give_damage early is
  inferred from the disassembly, not established.
- **Crash and hang logger** [code + offline]: a "CRASH?" line is a first-chance exception; the game could in principle still
  handle it (no handler for these codes is known in the game), so it writes no minidump; only the last-chance "CRASH" line is
  followed by watchmen_menu_crash.dmp (its result on the next line). The stack list is every value on the stack that points
  into a module's code, so it can include stale return addresses. A stack overflow gets a short line without time or module
  names. A "HANG?" line (20 s without a frame) can still be a very long load; it is followed by "cleared" when frames come
  back. Not counted as a hang (one INFO line, no dump): the game's WaitMessage (alt-tab), a wait inside user32.dll or
  binkw32.dll, the main menu, and the time after ReShade reports the swap chain or device going away until the next frame.
  One minidump of each kind per session; the next one replaces the file. The watchdog suspends the game thread for the time
  it takes to read its registers and stack; the hang dump holds threads, registers and stacks only.
- **First person** [measured: an earlier view heading made the hero walk toward the viewer; the current heading is the
  exploration camera's own, code; not run in the game]: the exploration camera's own smoothing and speed decide how the turn
  feels; the fight camera has no such heading, so in fights the view follows the hero's facing. Up / down uses the add-on's
  slider (the exploration camera's pitch is an orbit angle around the hero, not a look pitch). Whether the mouse also moves
  that orbit pitch visibly is not established.
- **Raw mouse** [code; not run in the game]: DirectInput in background / non-exclusive mode shares the mouse with the game and
  ReShade; whether ReShade's input blocking (overlay open) also blocks it is not established (the add-on drops motion while
  the overlay is open or the game is in the background anyway). The window is found by its class name "Watchmen 2"
  (measured in ReShade.log). Units are mouse counts: with a high-DPI mouse the Mouse look sliders need low values.
- **Physics gun in photo mode and with Freeze on** [code + offline]: it aims along the camera the game drew last (the photo
  camera, one frame old). The crosshair uses the same drawing path as "draw while the ReShade menu is closed"
  (experimental): whether ReShade shows it with the menu closed is a game test. While frozen, a held body is moved by setting
  every bone body's position, and the character's node moves with it; whether the game redraws the moved ragdoll while its
  clock stands still, and that it draws ragdoll bones against the node, are not established.
- **Physics gun turning** [offline]: a turned ragdoll turns as one piece, but its joints still bend; how far a fast turn
  stretches limbs is not measured. Frozen turning sets each bone body's orientation, as open as the frozen move itself.
- **Random dance choices and fidget moves** [offline]: the 26 fidget states are copies of the taunt state, which steps out
  at 90 % of its clip; whether every idle clip ends cleanly there (no slide, no turn) and whether the class takes 26 more
  states without a load problem are game tests.
- **Dancer outfits** [offline]: the dancer bodies are the NightClub models with their head, teeth and hair submeshes cut by
  a submesh-trimming tool that is not part of this repository (the toolkit parses the result). Whether the game draws them,
  the neck seam against the Bordello heads, the shadows of White2 / Black (their merged shadow hulls still include the cut
  head and hair) and the jiggle are not established.
- **Partner never attacks / Park the partner (experimental)** [code; not run in the game]: that the partner's attacks go
  through the four never-attack gates is not established (his AI may start attacks another way; then the refused count
  stays 0). That the AI pause holds him is inferred from practice mode (it holds enemies); his catch-up logic (the game's
  TeleportPartnerCloseToMe) may still move him when you go far away, and when that fires was not read. Parked below the
  level's kill floor, the game's out-of-world handling for a hero (possibly a checkpoint restart) is not read.
- **Mouse sensitivity** [code]: the game reads the value every frame, so the change is immediate. The vertical factor's
  patch replaces 5 bytes in the game's input code (checked first, put back at exit). Not tested in the game: whether a very
  high factor saturates somewhere downstream (the delta becomes the "virtual right stick"; a clamp there was not looked
  for). After "Switch everything off" or unticking, the game's own value is written back at the next frame; if the add-on
  is unloaded while ticked (game exit), the game recomputes the value at the next start.
- **Profile backups and code hooks** [code + offline]: the automatic backups made just before a restore or a save-editor
  Apply run on the game thread (one short hitch each): the step after them must not start before they exist. The start-up
  and "Back up profile now" backups run on a worker thread. A code-hook install whose rollback write also fails leaves that
  site holding the add-on's bytes until the next start, whose stale-hook cleanup restores it; a new install of that group is
  refused meanwhile. Every multi-site group says so in its log. The D3 constructor stub keeps 0x009BD401 as a literal
  (top-level asm takes no constants).
- **Camera, not tested in the game yet** (read from code; nothing ran against the game):
  - That nothing else writes the camera between the add-on's write and the drawing of the frame is read from code (the
    order of the game's frame function), not measured: P1 records "other writer seen" and the thread of each phase. If
    the view flickers between the game camera and the add-on's, that is the cause; tell us.
  - The mouse delta used in photo mode / first person is the game's own; how it behaves while the player is locked is
    not measured (P1 / P3 log it). The mouse wheel is not used yet (whether the game ever resets it is not known).
  - **Photo mode** uses the game's own player lock, which also clears a running combo (inferred). The 3D sound stays at
    the character. Hidden characters' shadows: unknown (please look). Co-op is refused (two viewports, and the game
    keeps normal speed there). The pause menu is not hidden.
  - **First person:** Nite Owl's head bone and whether the heroes have a separate head model are read from code, not
    measured (P2). Without a head model the raised near clip keeps the head out of view. "Movement follows the view" is
    an educated write (the exploration camera's direction); whether the game's stick direction follows it in the same
    frame needs P4. In "turn with the character" the game camera keeps turning with the mouse behind your view.
  - **Camera distance with a pad in fights** is not scaled yet: the fight camera's settings list needs P1's dump first.
  - **Finisher slow motion without removing the shots** is not offered: the cut sets the slow motion in the same game
    update it starts, so a write after the update is one frame late, and the multiplier also changes the physics rate
    (read from code). P5 measures it; the next build decides.
  - The finisher-shots box holds a developers' debug switch: that every finisher then plays in the normal camera without
    a stuck input or HUD is inferred (the game's own "invalid cut" path), not seen.
  - If another mod holds the SceneNode::Update slot, photo mode, first person, the field-of-view slider and probes P1 /
    P2 are unavailable (yellow line); the shake, distance and finisher boxes still work.
  - Unloading the add-on (this game never does) while photo mode is on would leave the game's player lock / HUD key in
    place until the level is unloaded (inferred): the add-on does not touch game objects while it unloads.
- **Overlays, not tested in the game yet** (read from code; nothing ran against the game):
  - That the render object's matrices at the moment ReShade presents are this frame's main camera is read from code
    (the order of the game's frame function); ov_camera measures it. The screen mapping uses ReShade's display size (the
    back buffer); a game render target of another size (not expected) would shift the markers.
  - Drawing with the ReShade menu closed is inferred from ReShade's design (an overlay titled "OSD" and the overlay
    event); it is experimental and ov_callbacks tells which path works. Without it the overlays show only with the menu
    open.
  - Bars, labels and numbers have no occlusion test: they show through walls (up to 60 m away).
  - Label widths are estimated (ImGui's exact text-measuring call returns a structure, which this add-on cannot call
    safely across the compiler boundary).
  - NPC info: the animation line shows the state id, play position and weight; the state / clip names wait for ov_npc's
    data (the shipped animation states almost all have id 0 [measured]). The root behaviour is matched by its type name
    ("Enemy", "Partner"); other AI roots show their type name only.
  - Damage numbers use the session-stats hook; hits on characters off screen are not shown.
  - The game's hidden statistics overlay: that it draws in the retail game is inferred; it is one number the add-on sets
    and sets back. If the add-on were unloaded while it is on (this game never unloads add-ons) the page would stay.
  - Engine log: 9 message sites and 44 math checks are left alone (their 4 bytes cross a 64-byte line, so they could not
    be changed atomically); about 160 calls that pass their text in a register are not covered; the viewer keeps the
    last 2048 lines.
  - `show_particle_stats` in `local_config.txt` does nothing in the retail game (written, never read; read from code).
- **Physics, not tested in the game yet** (read from code and measured in the exe, the level data and a
  PhysXCore.dll 2.8.1.6; nothing ran against the game):
  - Every PhysX function slot was measured in PhysXCore 2.8.1.6 (the game's own installer). The PhysX System Software installed
    on the PC decides which build loads (phys_layer and the start-up log tell); the test PC loads 2.8.1.58, where the same 24
    slots were checked to be the same functions [measured offline]. The add-on still treats 2.8.1.58 as unknown (it compares
    addresses), so nothing is written unless you tick the unknown-build box.
  - That the physics scene is idle and writable right after the game's update is read from code (the update waits for
    both scenes; the render step starts the next one); every write checks it first (the scene's own isWritable) and
    the phys_layer probe measures it.
  - **Bring enemies**: that enemies keep fighting after the teleport is inferred (the level's own triggers teleport
    enemies the same way). The standing spots are yours, so a spot on a ledge or a crate brings an enemy onto it.
  - **Keep dead bodies as ragdolls**: the CPU cost of many loose bodies and whether a dead body's capsule keeps falling
    are not measured (phys_corpses). The levels' "freeze active ragdolls" triggers (9) no longer remove the body while it is on (it stays kept); they still
    stop its per-frame animation update. Turning
    it off lets the bodies freeze within 3 s by the game's own rule.
  - **Keep dead bodies when tidied**: more bodies stay in memory than the level designers planned (phys_corpses logs the
    memory). An area that becomes active again just lists the body again (inferred harmless).
  - **Bodies, kick and gun** act only on bodies that still have their ragdoll; frozen bodies cannot be moved. The gun
    finds the prop collision group by its own groups list (dead bodies, ragdolls, props; the prop group is inferred, the
    crosshair line of phys_layer settles it). Held bodies can be pushed into walls.
  - **Noclip**: that the game's character controller does not move the frozen capsule itself is inferred; if it does,
    noclip stops by itself ("the game moved the hero") and the probe phys_capsule tells by how much. The wall check uses
    a capsule a little smaller than the hero's (0.40 x 1.2 m) around the body's centre; the real offset between the body
    and the character comes from phys_capsule. The hero plays his falling animation while flying.
  - **Real collision between you and dead bodies** is not built (probe first: phys_collision decides between one switch
    and a mask change that would also make the camera and AI see bodies).
  - Not feasible: moving a body that has already frozen (its physics is gone; only a static picture stays).
- **AI and heroes, not tested in the game yet** (read from code and from the level data; nothing ran against
  the game):
  - **Practice mode**: that paused enemies keep reacting to hits, fall and get up is inferred (the pause switches off
    their behaviours, not the character); that the game's own "react to an attack" message would still reach a paused
    behaviour is inferred too, hence the hook. The game marks a paused enemy by switching off its active root behaviour
    (and every node below it) [code]; the add-on still repeats the pause every 2 s (harmless). Enemies a level script is moving are skipped, so a
    scripted fight can still run around the dummies.
  - **Dance**: a move is played with the game's "force this animation" command; the AI is paused so it does not leave
    the move. Some ids (fighting stance, Beckon) belong to several animations: which one the game picks is not known
    (ai_npc). Gestures and fidgets without an id are not offered yet (ai_anim_tree first).
  - **Clear the room**: the kill is the game's own; enemies the level keeps alive on purpose (minimum health) are left
    alone, so a scripted survivor stays. That every encounter's "all dead" action fires and spawner waves continue is
    inferred from the code (the same path as a normal kill).
  - **Reset fight** reloads the checkpoint: respawning only one encounter is not possible (read from code).
  - **Hero speed** changes animation speed; running speed follows it only up to the game's limit of about 7 m/s per
    direction (read from code; ai_speed measures it). Counters and combos get faster too.
  - **Swap heroes**: the game's own binding is used, but whether the partner AI follows the swapped player, and whether
    hero-specific doors and use triggers accept the other hero, is inferred (ai_swap). The game mode is not changed:
    the save, achievements and the "player died" restart stay the original hero's; that is why both heroes are kept
    invulnerable while swapped.
  - **Weapons**: Rorschach takes the weapon with the steps of the game's disarm move; that he then attacks with the
    weapon moves is inferred (ai_weapons shows the weapon's state). Nite Owl: not feasible.
  - **Skip camera scenes**: the skip button the game checks (attack, or the player's button 2 for a one-player scene) is
    read from code, not tried on PC (ai_scene). A scene skipped early still runs its end action, but things it starts on
    a timer still happen later; a gameplay scene (lift gate) should be tried once before relying on it.
  - **Counts**: the three counting hooks sit at the start of the game's own logging / achievement functions, which the
    game calls for every finisher, named combo and thrown enemy (read from code; ai_hits cross-checks). Counter attacks
    are not counted yet.
- **Sound and ReShade compatibility, not tested in the game yet** (read from code and from the ReShade 6.8.0
  source; nothing ran against the game):
  - **Sound**: the SoundCtrl commands are the game's own and run right after the update like the teleport's commands
    (inferred to work the same way). Which category the **enemy voices** group belongs to is not known yet (probe audio):
    enemy shouts may follow Effects instead of Voice. The game puts the factor back to 1.0 when it reloads its settings
    and while its audio options are open; the add-on applies your choice again within about 1-3 s (pausing 15 s if the
    menu keeps resetting it), so a short burst of sound can come through. When the add-on unloads it leaves a factor
    below 1 as it is (game objects may be gone) until the game's next settings reload or Options visit. No master box.
  - **ReShade self-test**: it is the first part of the add-on that calls ReShade's own C++ interface (only calls that
    return plain numbers or pointers; checked at build time, and the test stops at once if ReShade does not answer
    "d3d9"). Whether the game clears its depth buffer before ReShade reads it (a flat depth sample) is open (probe
    depth_timeline). The test counts frames only while it runs; the depth table is kept from the start (a few
    lines of bookkeeping per created buffer).
  - **Depth sample (experimental)**: it draws one 16x16 pass on the game's device inside ReShade's own frame and restores
    the device state the way ReShade does; on a device without hardware vertex processing, or on a pure device (flag
    0x10, which the game asks for; whether ReShade passes it on is open, the self-test report prints the native flags), it is skipped. GPU timestamps
    (experimental) may read "not ready" on some drivers.
  - **Input test**: the mouse is not measured (the game reads the cursor position, which ReShade freezes while blocking);
    gamepads are never blocked by ReShade.
- **Game speed above 1** has not been tried in game. That physics stays stable is inferred from the engine's fixed
  physics step; above about 8 x fps / 60 times speed (2.67x at 20 fps) physics falls behind scripts and animation.
  Combat timing windows shrink with speed (harder, nothing breaks). Cutscene speech does not follow the speed.
- **Stats:** the Underboss's defeat is scripted and is not counted as a knockout. Fire and triggers count as damage
  taken, not as hits. Partner damage taken is not counted (the partner cannot be knocked out).
- **One-hit kills / Also bosses** can rush scripted fights. Enemy health is done as "damage to enemies / health": the
  finisher prompt still appears at the same health fraction as normal, and with Damage taken by enemies above 1 fewer
  counters turn into finishers (the game predicts that from the real health).
- **Never attack, exact one-hit kills, void rescue, knockback and normal speed in paired moves, not tested in the game yet:**
  - **Never attack:** that the library Dominatrices jump down when they only approach is inferred from the level data
    (their jump triggers fire when they move into them; idle enemies never move). Attack requests already queued when you
    switch the mode on are refused one by one until those enemies leave their attack state; a boss fighting next to
    them may wait a moment then (inferred). A scripted follower that is stuck no longer swings to get free; it relies on
    the script's own patience (inferred harmless). No incoming attacks means no counter prompts: counter achievements
    and any "player was hit" script cannot happen (none found in Bordello; Nightclub and Streets of Riot not checked).
    Ragdoll hits, fire, kill volumes, the Twilight Lady and the Underboss still hurt you. If a read fails, the attack is
    let through (the game's behaviour).
  - **The launch itself is not explained yet.** Ruled out from code: the 100000 damage (nothing reads the amount for
    pushes or ragdolls), 2x physics tunnelling (the physics step stays 1/60 s and speeds are clamped), the x10 damage.
    Candidates (inferred): the joint that ties you to an enemy during a counter / throw when one-hit kills killed him
    mid-move; a dying ragdoll inside your capsule; an animation-placed move against a dead partner. The add-on avoids
    the first by not one-hit killing in paired moves; the void rescue is the safety net and the launch recorder is there
    to name the cause.
    With "Also during counters, throws and grabs" ticked, the first candidate is possible again.
  - **One-hit kills in paired moves:** the guard (physics state 3 or a joint partner) also catches some ordinary
    animation-placed attacks, which then deal normal damage: one-hit kills may feel inconsistent there.
  - **Void rescue:** whether the game's teleport also stops the hero's fall speed was not read; the add-on checks 0.3 s
    later and teleports once more if he drifted. "Let the game restart" pauses the game's heroes-invulnerable switch,
    which covers both heroes, for 2 s. The KillNode height is read as a scene node position (inferred). Long-fall rescue
    (no KillNode) can in theory catch a real 12 m+ drop lasting 1.5 s; where a KillNode exists it waits 4 s.
  - **Knockback:** the game's "safe ragdoll collision" is not requested (it crashed the game [measured]), so a dying
    flung body can shove your capsule as any ragdoll can; the launch vector stays set until the next ragdoll start (the add-on clears it after 1 s if no ragdoll used it).
    Bodies at 25 m/s (a death ragdoll's mean speed; single bones up to about 45 m/s with the launch) can pass thin walls.
    A living enemy stuck on geometry while still ragdolled waits until it gets up before it can be handed to the game. "Ragdoll on every hit" plays the knock-down slow motion each time; enemy types
    without a knock-down animation may react differently. The damage-struct fields from +0x20 on are known from their
    order, not from disassembly. The hand-off rule uses the game's own "last position on the AI mesh" (read from code);
    the 5 m fling, 4 m distance and 3 s are chosen margins (inferred). In a level part without an AI mesh it never
    hands anyone over (an enemy below the KillNode is still killed by the game itself).
  - **Normal speed in paired moves:** the benefit is inferred (placed moves take normal-size steps); the game speed
    visibly drops to 1x during counters and finishers. Turn it off in the Cheats section if you prefer.
- **Aggressive** wakes enemies the level placed waiting (Bordello 30, Nightclub 68, Streets of Riot 44): ambushes and
  zones can break. Bosses are excluded.
- **Unlock all:** upgrade pickups in levels loaded while it is on are hidden (untick and reload the level to collect
  them); a checkpoint reached meanwhile autosaves as usual. Recomputing the maximum on untick uses the game's own
  per-hero command (not tested in the game).
- **Checkpoint select:** the full route (write the checkpoint, then the game's own load request) is put together from
  code; each step matches what the game's own restart does, but the add-on's exact combination has not run. The next checkpoint
  you reach autosaves as usual and can record progress you skipped (the confirmation says when).
  Not tested in co-op. Quick jump can leave the level in a mixed state.
- **"Held by a cutscene"** is detected through the player's lock list (inferred); there is no global "movie playing" flag.
- **Teleport** does not stop you landing inside walls or over kill zones; whether "Also tell the camera" snaps the
  camera is unknown (off by default).
- **Hotkeys** depend on ReShade's keyboard hook; whether ReShade blanks keys while the overlay is open is not tested
  (the menu ignores keys for 0.3 s after the overlay closes). No on-screen message for hotkeys yet: the log has them.
- **Settings crash guard:** quitting normally within 60 s of changing an option also counts as "did not end normally"
  (the add-on cannot see a normal exit in this game); press Apply saved settings at the next start.
- **Controller:** the game also sees the pad while you use the menu (ReShade does not hook XInput); use the freeze box.
  Opening the overlay needs the keyboard.
- **Not built** (optional in the specs): blocking the pad from the game while the menu is open, a pad
  button chord to open the overlay, the hotkey toast, a "real max health" enemy health option and the per-frame
  "approximate" stats fallback.
- Unchanged from the 0.1.x releases: Dominatrix_3 by rotation, Bordello changes apply on level load, eyelash coordinates only for
  heads loaded after the tick (the soft edges switch on and off at once), infinite rage changes combat a lot,
  "Invulnerable heroes" does not stop falls / kill zones / scripted deaths.
- The 0.1.4 changes (soft eyelash edges, lash coordinates, Skin check, data warning), not tested in the game yet:
  - **Dark face with white body / white hands: cause found, fix not yet seen in the game.** The build tool of the 0.1.2 /
    0.1.3 data cut the dominatrix file into fixed-size pieces and the game reads a setting only within one piece (read
    from code). The 0.1.3 data cut Dominatrix_5's skin settings after the body record (dark body, white hands); the
    0.1.2 data cut them earlier (white body and hands). The 0.1.4 data cuts only between settings. Measured: the 0.1.3
    log shows her stored skin settings at 332 characters instead of 909.
  - **Soft eyelash edges is a change of how the game draws, not a new texture.** The lash texture is still the small
    128 x 128 one (Twilight Lady's is 512 x 512), so the lashes stay a little blurrier than hers up close. Blended
    drawing means the game sorts the lashes with its other see-through things; if lashes show through hair or flicker,
    untick the sub-box and tell us.
  - **Soft eyelash edges only reaches heads of characters the game has active** (it looks at what their faces are
    drawn with, once a second). A head seen only in a cutscene might keep hard lashes. Unticking (or the Bordello box,
    or "Switch everything off") puts the original settings back on every lash sheet the add-on made soft, even if no
    character draws with it at that moment; a sheet from a level unloaded since is simply forgotten.
  - **The Skin check's "truncated" test knows the game's own lengths** (909 / 561). Dominatrix_3 data built with extra
    skin records (`build_d3.bat --dominatrix1-skin`: 735 for Dominatrix_3) is longer, not shorter, so it is not flagged.
- **Profile: what only a game test can show.** That the game runs its own save and load when the add-on
  sends them from the main menu is inferred from code, not measured; the same mechanism is used by
  the teleport. Whether the game saved is decided by `PROGRESS.kpw` itself, not only by the game's "saving" flag (a fast
  save can start and end between two frames): if the file did not change, the edit is undone in memory and nothing is
  written; if it changed, it must equal the edit (else red, and the backup made before the edit is offered). If the
  reload does not start, the restore stays armed for the next start. Also not measured: the 15-frame wait between the two reloads, that
  the engine path and the folder next to the game agree, and the game's "saving" signal.
- **Profile:** the game's own saves are not atomic (it empties the file, then writes it): a crash during a checkpoint
  save can still damage the profile. The add-on's backups are the protection; it does not change how the game saves.
- **Profile:** whether Steam Cloud syncs `SaveData` for this game was not checked; if it does, a download at start could
  undo a restore.
- **Profile:** tutorials can only be reset, not edited one by one (the ids in the profile tested, 2 and 51-60, have no names in
  the Part 2 data). The counters are not used by Part 2. `SETTINGS.kpw` is view-only (shown from the file, not from
  memory); it is only ever written by a restore you choose.
- **Profile:** if the add-on is loaded after the game has already read the profile (not the case with ReShade normally),
  a restore pending from the last session is offered at the main menu instead of running at the title screen.
- **Send logs:** not run in the game yet. Copies are snapshots: a log that keeps growing is copied up to the
  size it had when the copy started; a log over 64 MB is copied as its last 64 MB, any other file over 64 MB (except
  crash dumps, limit 200 MB) is skipped with a note. A file another program holds open WITHOUT read sharing cannot be
  copied (listed as FAILED with the Windows error). ReShade keeps `ReShade.log` open while the game runs (measured); that
  it lets others read it is inferred (the offline test copies a file held open for writing with read sharing only, and
  reports one held with no sharing at all as FAILED). Each report reads the two Dominatrix_3 block files (about 140 MB) for their SHA-256 unless
  "Verify Dominatrix_3 files" ran in this session. "Open folder" uses Windows Explorer (ShellExecute "explore", on a
  separate thread; not testable offline); "Copy path" needs the clipboard entry of ReShade's ImGui function table
  (present in ReShade 6.x's table [code: reshade_overlay.hpp]; not tried in the game). The add-on's own log and
  settings file still need a short enough folder path (folder + `watchmen_menu.ini.tmp` at most 259 characters, folder +
  `watchmen_menu.log` likewise); a path that is too long is reported on the panel and in ReShade.log; the report
  itself handles longer paths. On a full disk
  the report says so and keeps what it could write (an incomplete copy and this report's crash dump copies are
  removed, an incomplete `REPORT.txt` kept). Reports are never deleted by the add-on. Free space is checked before each
  copy, not during it: another program filling the drive at the same moment is not prevented. If the game is still
  saving 5 s after the press (or with an unsupported exe), the two profile files are copied by the report thread
  instead; a file that changes while it is copied is copied again and, if it keeps changing, kept with a note. ReShade's
  own files (`ReShade.ini`, presets) are copied by the report thread while ReShade runs; if ReShade rewrote one at that
  moment the copy is checked the same way. That background priority reduces stutter is not measured (Wine refuses
  it; Windows documents it).
- **Profile:** the profile section cannot open Explorer ("Write the backups folder path to the log" writes the path instead) and
  has no delete button; the list shows the newest 40 backups (and reads at most the newest 2000 folders per location). Greyed-out buttons show their reason as a line in the
  panel, not as a tooltip. Counters are changed with buttons (0 / +1 / +10 / +100 / +1000), not typed.
- **Measured offline only:** every number below (VirtualQuery calls, microseconds per call or per frame) was measured under
  Wine on the test host, not in the game:
  - **Memory checks:** a READ of game memory that the per-frame cache already found accessible is trusted for the rest of
    that frame step (about 40-60 microseconds offline), not checked again; if another thread of the game freed that memory
    in exactly that window, the read would still fault. Writes always ask Windows first. [code; the window inferred]
  - **Engine log (experimental):** a call site that fires 2000 times or more within one second is put back to the game's
    own empty function by itself, so its messages are not captured any more until you untick and tick its box again.
  - **Log lines** longer than 4095 characters end in " [truncated]" (none is expected; the longest is about 560).
  - **Dominatrix_3:** within one level load the header that matches the streams already read is kept; a box change in
    the very frame a load starts applies one load later [inferred]. After the add-on is unloaded (which this game never
    does) every header open follows the box again.
  - **PhysX:** offline, the physics calls (bring / stack / kick bodies, gun, noclip / fly) are tested only against fake
    PhysX objects with the 2.8.1.6 layout. In the game they have run on PhysXCore 2.8.1.58 (see the top of this file).
  - **Bordello file hook (by design):** once the Bordello box was ticked, the hook on the game's
    Fragment::ReadHeader stays installed for the rest of the session, also with the box unticked: it only looks at the
    sizes of each loaded fragment (1-2 memory checks for an unrelated file, measured offline) and needs to see the
    Bordello Enemies fragment for the "Last Bordello load" line.
  - **Settings file in the background:** the file is written by a short add-on thread (temporary file,
    flushed, then renamed over the old one), so if the game crashes during that write the old file stays complete. The
    "written" log line comes one frame after the write. If the add-on's unload runs at all (this game does not unload
    add-ons), its last save waits up to 2 s for a write in flight and then writes on the
    closing thread (if that write is still running after 2 s, the last save is skipped and logged; the next start may
    then show the "did not end normally" line). The save made when saved settings are restored at start is still written before the restored options act
    (the crash guard needs it on disk first).
  - **Engine log site switch-off:** a call site restored as "too frequent" stays the game's own until you untick and tick
    its box; the 2000-per-second limit is a fixed number chosen offline, not measured in the game.
- **Exe check:** 14 pieces of game code must match, or the menu does nothing. The feature code sites (12 for the 0.1.x
  features, 10 for the 0.2 features, 15 for the profile features) are checked too; if one differs, only that part switches
  off and its section shows a yellow line.

