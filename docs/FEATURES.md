# Watchmen Menu 0.2.0 — what it does

Every section of the panel, box by box. Install, uninstall and the supported exes are in `README.md`; what is known not to work or has not run in the game in `KNOWN_LIMITS.md`; how the hooks work in `INTERNALS.md`.

The add-on runs on `KapowMultiDEDRM.exe` and on the Steam `KapowMulti.exe` (the same code once its wrapper has run); the panel's
"Exe: ..." line names the one found. On the Steam exe the game has 2 GB of memory (it is not large-address-aware) and a yellow
panel note says so. With an unsupported exe (the red "Unsupported build" line) the add-on installs nothing and writes no game
memory; it writes a read-only probe of that exe to `watchmen_menu.log` (lines starting "PROBE", at start-up, at the first frame and
300 frames later): the build check's fields, the section table, the code CRC32, every signature and the loaded modules.

The window starts with a row of **quick toggles** (Invulnerable, Infinite rage / charge, Game speed, Freeze while menu
open, One-hit kills, Session stats), then one section per topic. Status, Cheats, Bordello and Log are open at the
start; click (or press A on the pad) a section title to open the others.

**Status:** Rorschach and Nite Owl (player, AI partner or AI opponent), health / max, rage or charge meter, position;
game mode; the level (from the last checkpoint); game speed, and **Effective speed** = the game's own slow motion x the
menu's speed.

**Cheats**
- **Invulnerable heroes**: the game's own "heroes can't be hurt" switch. Ticking it also ticks the AI partner's own
  box (AI partner section); you can untick the partner box separately. After a level change, unticking puts back that
  level's own value (the saved flag is remembered per level).
  - **Also keep health full (fallback)**: tops up health every frame (the AI partner only while its own
    invulnerable box is ticked).
- **Infinite rage / charge (meters never go down)**: decreases are blocked in the game's code (six small hooks, see
  `INTERNALS.md`); the bar still fills by fighting. Sub-boxes **Also keep full (fallback)** and **Keep Nite Owl's
  electric armour up**. The partner's box is in the AI partner section.
- **Change game speed**: slider **0.10x to 3.00x** and buttons x0.25 / x0.5 / x1 / x2 / x3. The slider starts at
  0.50x, so ticking the box, the quick toggle or Ctrl+F5 slows the game at once.
  - Below 1 = slow motion, above 1 = faster. The game's own slow motion (finisher cuts, knock-downs) still applies on top:
    a finisher cut at 0.07 with the menu at 2x runs at 0.14.
  - **Single player only.** In co-op the game itself refuses speed changes, and so does the menu (yellow line).
  - While a level loads, the menu holds the speed at 1.0 (a frozen or slowed game would stall the load).
  - Above 1x, if physics (ragdolls, thrown bodies, cloth) cannot keep up at your frame rate, a yellow line says
    "Physics is falling behind at this speed": lower the speed. At 3x this needs a frame rate under about 22 fps.
  - Speech in in-engine cutscenes plays at normal speed while the animation is faster or slower.
  - **Normal speed during counters, throws and finishers** (shown above 1x, on by default): while your hero
    is in a paired or animation-placed move, the menu runs the game at 1x and goes back to the slider value when the move
    ends. Physics itself does not tunnel at 2x (its step stays 1/60 s and character speeds are clamped: read from code);
    what does grow per frame at higher speed are moves the game places directly (finishers, counters, grabs). The line
    "Above 1x, moves the game places directly take bigger steps per frame. Void rescue is on/off." turns yellow below 40 fps.
- **Freeze the game while this menu is open**: single player only. **Freeze the game now**: freezes until you untick it
  or press the freeze hotkey (Ctrl+F6), also with the menu closed.
- **Enemy mood** (one choice):
  - **Enemies: game default.**
  - **Enemies never attack (they still approach)** (the recommended passive choice): enemies behave as the
    game wants (chase, circle, jump down from galleries, follow the level's scripts) but every time one would start an
    attack, a counter after a block or a grab, the add-on answers "no" at the game's own decision points (four small
    code hooks, installed the first time you choose it). The Twilight Lady and the Underboss are left alone. It is off
    in the Tutorial level (its block / counter lessons need incoming attacks). With no incoming attacks there are no
    counter prompts. Damage that is not an attack (falls, fire, kill volumes, thrown bodies) still reaches you. The panel
    counts what was refused (queue, attacks, counters, other attack starts).
  - **Enemies ignore you (idle)**: enemies stand still and ignore you, even when hit.
    **Yellow note:** it can stall scripted fights (e.g. the Bordello library: the Dominatrices on the gallery never jump
    down and the door stays locked) - switch to Never attack or Game default if a fight does not continue.
  - **Enemies aggressive (experimental)**: enemies the level placed waiting attack as soon as the level has woken them.
    Aggressive can pull enemies out of an ambush or out of their zone: switch back before scripted scenes.
  - Bosses are never touched by any of them. Ctrl+F7 cycles default > never attack > aggressive; "ignore you (idle)"
    is in the menu only.
- **Log each character's outfit at spawn** (read only, this session): one log line per spawning character: the
  outfit (collection member) it took, its head index, the model names and the texture-sheet description it got. The NPC
  info overlay names each enemy's outfit from the same call (Dominatrix_4 instead of the skeleton's name).
- **Shuffle enemy outfits** (saved): each spawning enemy whose type has several outfits gets one drawn at random
  from those used least so far, instead of the first in list order (the game hands them out 1, 2, 3, ... the same way on
  every attempt). Every outfit still appears once before any repeats. Outfits a level asks for by name and weapons are
  unchanged. Takes effect for enemies spawned from then on; reload a checkpoint to redraw a fight. The panel shows the
  picks and, for the largest outfit list seen, how many came from each position (up to 32 positions).
- **Allow enemies to wear dancer outfits** (Bordello section; saved; off by default): Bordello data with the dancer content adds
  the NightClub dancers' bodies as three Dominatrix outfits (Dancer_1 .. _3: red hot-pants suit, silver suit, leopard bra with brown
  hot pants), each with a Bordello head and hair. With the box off they are never handed out; ticked, they are dealt like any other
  outfit (with the shuffle, at random; without it, after the first 20). Only with data whose manifest lists dancer members; the line
  under the box says whether the data in use has them. Takes effect for enemies spawned from then on.

**Combat** (one small hook in the game's damage function, installed the first time an option leaves its default)
- **Damage taken by you (heroes)** x0 .. x4 (0 = no damage), **Damage taken by enemies** x0.1 .. x10,
  **Enemy health** x0.25 .. x8 (enemies need this many times more hits). Buttons for common values.
- **One-hit kills**: an enemy dies from the first hit by Rorschach or Nite Owl. The hit deals exactly the
  enemy's remaining health (+1; health / its damage factor + 1), not the game's 100000 kill value, so the game's death
  path, events and stats see a normal-sized number. Death animations, ragdolls and fight scripts work normally. Hits from
  enemies or the environment are not changed.
  - **Counters, throws and grabs** (paired moves) deal normal damage and finish their animation; the next hit kills
    (safer: the hero is joined to the enemy during such a move). **Also during counters, throws and grabs** turns that off.
  - The game's own kills (100000 or more: falling out of the level, kill volumes, finishers, scripted deaths) are never
    scaled by any damage option. With "Damage taken by you x0" the game's out-of-world kill therefore works again for an
    unprotected hero (the game restarts the checkpoint).
- **Also bosses** (off by default): Underboss, Twilight Lady and the versus opponent get the same treatment, but they
  cannot die before their script allows it: one hit takes them to their next phase.
- The section shows the hook state and counters (hits, changed, one-hit kills, boss hits left alone, game kills passed,
  paired hits left normal).

**Physics: knockback and void rescue**
- **Enemy knockback** x1 .. x20 (x1 = the game's own; buttons 1 / 3 / 5 / 10 / 20). Enemies only: hits by you or your
  partner push living enemies harder (capped at the game's own movement limit of 7 m/s), and an enemy killed by the hit
  flies further (the death ragdoll speed 3.5 x the slider, capped at 25 m/s, plus a launch away from you and a little up,
  capped at 20 m/s). Heroes and your partner are never pushed by it. One small hook on the game's give_damage function,
  installed the first time you move the slider or tick the box.
- **Ragdoll on every hit**: every hit by you or your partner uses a knock-down reaction; the game's knock-down slow
  motion plays each time. The hook line counts hits where the game replaced that pose before using it.
- The hook line also counts kills by your hits and, of them, kills where the game skipped its death fling (the
  lead for enemies that vanish on a one-hit kill). These two count even at x1 once the hook is installed.
- **Also bosses** (off): Underboss, Twilight Lady, versus opponent. Can break their scripted phases.
- The game's "safe ragdoll collision" request after a killing hit is not sent: the game keeps the
  killed enemy's body in a list for 1.5 s without checking that it still exists, and a flung body removed meanwhile
  crashed the game (measured). A living enemy that was flung (its ragdoll started and it flew 5 m or more) and, once
  back on its feet, stays off the level's AI walking mesh for 3 s (more than 4 m from the last mesh position the game
  keeps for it) is handed to the game's own out-of-world kill, so "kill everyone" fights still finish; if there is no
  KillNode, it is put back where it was hit. Enemies only knocked down (no fling) are never moved.
- **Void rescue: bring a hero back when he falls out of the level** - the box shows whether it acts now. (Below the
  level the game kills a hero every frame; invulnerability blocks that kill, so without the rescue he falls endlessly:
  read from code.)
  - **Automatic** (default): on whenever Invulnerable is on (with or without Keep health full; Keep health full alone
    does not switch it on). Without protection the game handles falls itself (it restarts the checkpoint).
  - Tick it while it shows unticked to switch it **on by itself**: then it also acts without protection, just before
    the game's out-of-world kill (only when he drops 3 m below the ground he walked on, so a jump on a floor close to
    the KillNode does not count). Untick to switch it off; the **Automatic** button goes back to the default.
  - **Put him back where he last stood** (default) or **Let the game restart the checkpoint (while invulnerable)**: the
    protections of that hero are paused for 2 s so the game's own restart can happen.
  - It acts when a hero is below the level's KillNode (Bordello and Nightclub y -5.0, Streets of Riot -6.03: measured in
    the level files), or after a long fall (12 m below the last safe spot: 1.5 s with no KillNode, 4 s otherwise). At most
    one rescue per 1.5 s and 3 per 20 s. A refused teleport (he is in a throw, a charge, on the grapple ...) is tried
    again after 0.5 s, then 1 s; after 3 refusals in 20 s a yellow line says "Use a checkpoint", and it keeps trying
    every 2 s. After a launch (more than 8 m in 0.25 s), where he lands is not used as a safe spot until he is back
    where he stood, reaches a checkpoint or is rescued, so a rescue never puts him back outside the level. Every rescue
    is logged with the positions. Partner: the same with its own invulnerable box. If another mod holds the game hook
    the rescue needs, the box is greyed out with "Void rescue unavailable".
- **Launch recorder** (on): when a hero moves more than 8 m in 0.25 s (or 3 m in one frame, not on the grapple), the
  log gets the last 64 frames (position, physics state, joint partner, ragdoll) and the last 16 damage hits. Read only.
- **Unlock all abilities (this session only - nothing is saved)**: the game's own "all abilities unlocked" switch.
  Rage / charge maximum becomes 2.40. It is written only while you are in a level (never in the main menu) and is
  put back when you untick or go to the main menu. If the level was loaded or restarted while it was on, the game
  itself gave the heroes 2.40; when you untick, the menu asks the game to work the maximum out again from your save
  (right after its next update). The menu never calls the game's own "unlock all" command, which would write every
  unlock into your save, and the box is **not** kept in the settings file (every game start begins with it off).
  Upgrade pickups in a level loaded while this is on are hidden; untick and reload the level to collect them.

**AI partner** (greyed out in co-op or when there is no AI partner)
- **Invulnerable (AI partner)**, **Damage taken (AI partner)** x0 .. x4 (the partner never dies from damage anyway),
  **Infinite rage / charge (AI partner)** (works together with the main box in Cheats).
- **Partner never attacks (experimental)** (session only): the four never-attack gates (installed the first time,
  as for "Enemies never attack") refuse the AI partner's attack starts; he still follows you, moves and blocks. The line
  under the box counts the refused starts. Whether all of his attacks go through those four gates is not established: if
  he still hits, the count stays 0 and his AI starts attacks another way. Let through (counted on the same line):
  an attack the game forces (ExecuteAttack's force flag) and his attacks inside a paired move with you (double-team
  finishers), so a script waiting for them does not stall.
- **Park the partner: he stands still (experimental)** (session only): the partner gets the AI pause a practice
  dummy gets (his move speed 0, then his behaviour handler's set_pause(1)), right after the game's update. Once a second
  the add-on checks whether the game switched his AI back on (a script, his catch-up logic) and pauses him again; the line
  under the box counts that. Untick: his AI back on (unless the game had paused him itself and never switched him on
  while parked). A level change forgets him.
  To park him somewhere else: Teleport, Partner "own saved spot", then tick Park; keep the spot above the level's kill
  floor.
- A line with the partner's health, meter, invulnerable state and damage factor.
- The partner is found with the game's own rule (playable, no player, AI not hostile). The versus / end-battle
  opponent hero is not treated as the partner; the session stats count it as an enemy.

**Session stats** (box **Count session stats**; one small read-only hook at the end of the game's damage function)
- "Session stats (since HH:MM, N min)" with **Reset** and **Copy to log** buttons:
  - **You:** hits, damage, knockouts; **Taken:** hits, damage, downed; **Partner:** hits, damage, knockouts;
    **Other knockouts** (environment, enemies hitting enemies).
  - A hit = an attack that took health. Thrown / tumbling bodies and fire count as damage, not as hits.
    Damage = health actually lost (overkill not counted). Knockout = an enemy's health went to 0 by that hit.
- **Time in level** (real time since the level was loaded or restarted).
- **Best chain**: your longest run of hits on enemies, each within 3 s of game time of the one before (a hit
  that costs you health ends the run). In Copy to log and Reset.
- **Also count finishers, stomps, throws and named combos (experimental; 3 code hooks)** (saved as
  `[ai] stats_extra`): three small hooks at the start of the game's own logging / achievement functions for finishing
  moves, named combos and thrown enemies (the game calls them even though its session log is off; they only count, then
  the game's function runs as always). Panel: "Finishers / Stomps / Throws / Combos / Best chain", and the partner's apart.
  Counter attacks are not counted yet: the game never sends its own counter message (probe ai_hits collects the data).

**Checkpoints and levels**
- "Current: Bordello, checkpoint 930 (CheckPoint04)"; a **Level** list (Nightclub, Streets of Riot, Bordello) and its
  checkpoints, from the game's level data.
- **Load selected checkpoint**, **Restart at last checkpoint**, **Restart level from the start**: each asks first
  ("Load? / Cancel", Cancel selected). The level reloads like the game's own "Restart from checkpoint"; enemies and
  items reset. The game autosaves at the next checkpoint you reach, as usual.
- **Saved progress:** the section shows your furthest saved checkpoint for this game mode (read from your profile).
  If you pick a checkpoint beyond it, the confirmation says so: reaching the next checkpoint then saves that progress
  as if you had played it. "Go to a checkpoint position" shows the same line in yellow.
- Refused, with the reason in yellow: in the main menu, while a load is running, while the game's pause or game-over
  menu is open, while something pauses the game, for a checkpoint the running level does not have, and twice
  within 2 s. While a cutscene or scripted sequence holds the player, the first press is refused and a second press
  within 3 s goes ahead. If the game has not started the load after 10 s, the menu takes the request back (the log
  says "request withdrawn"), so the level does not reload later by surprise.
- **Allow quick jump without reload (experimental)**, off by default: jumps to a checkpoint of the current level
  without reloading. Enemies, doors and scripts keep their current state, so the level can end up mixed. It asks
  first, like the loads, and a second jump within 2 s is refused.
- Tip: "Restart at last checkpoint" applies a change of the eyelash and gimp parts of the Bordello box at once; the
  Dominatrix_3 part changes only at the main menu (see Bordello).

**Teleport** (current level only)
- Four slots: **Save** stores the active hero's position and facing (and the AI partner's); **Go** puts the hero back
  there. **Partner:** next to me (default) / own saved spot / leave. In co-op the other hero is a player and is never moved.
- **Go to a checkpoint position**: the position the game itself uses for that checkpoint (no reload).
- Refused when the hero is dead, ragdolled, in a finisher / climb animation, charging, on the grappling hook, held
  by a cutscene, or the slot belongs to another level.
- **Also tell the camera (experimental)**, off by default.
- The teleport is sent right after the game's own update (a pointer swap in the game's SceneNode table, installed on
  the first Go). It does not stop you landing inside a wall or above a kill zone: save slots where you stood.

**Camera** (section Camera). Everything here is off until you tick it. Single player, except the
field of view and the shake boxes (both heroes in co-op).
- **Gameplay camera field of view** with a slider **x0.60 .. x1.60** (buttons 0.8 / 1 / 1.2 / 1.3 / 1.5): the game's own
  field of view times the slider, written right after the game's update and put back before the next one (so the game's
  own logic never sees it and nothing adds up). Finisher / counter shots keep their own field of view unless you tick
  **also during finisher shots**.
- **No camera shake**, **No hit recoil (tilt and zoom kick)**, **No low-health camera roll**: the game's own "this effect
  is running" switch of each camera effect is held at 0 (read from code: the camera applies an effect only while it is
  1). Unticking the roll box sets the roll back on.
- **Gameplay camera distance (experimental)** x0.50 .. x2.00: scales the distances in the character camera's own table
  (applied 0.3 s after you let go of the slider, and again after each level load; unticking puts the game's values back,
  except a value the game itself changed meanwhile). Mouse play uses this always; with a pad, fights use the game's own
  distance until the next update of the add-on (the fight camera's settings need probe P1 first).
- **No finisher / counter camera shots (experimental)**: holds the developers' own "treat every cut as invalid" debug
  switch of the finisher camera, so finishers and counters play in the normal camera. The finisher slow motion goes with
  the shots (it is started by the cut camera). Greyed out in co-op.
- **Photo mode (experimental)**: tick **Allow photo mode (experimental)**, then **Photo mode: start** or **Ctrl+P**
  (with the menu closed). The game freezes (box, on by default), the player is held with the game's own lock, the HUD
  (with tutorial pop-ups, combo display and use icons) and the subtitles are hidden with the game's own switches (two
  boxes), and the view becomes a free camera starting where the game camera was:
  - keys: **WASD** move, **Space / C** up / down, **mouse** look, **Shift** fast (x4), **Alt** slow (x0.25), **Q / E**
    roll, **+ / -** field of view (1 degree per press), **R** resets roll and field of view, **Backspace** goes back to
    the start;
  - pad: left stick move, right stick look, **LT / RT** down / up, **LB / RB** roll, **A** fast, **X** slow, **D-pad
    up / down** field of view, **Y** resets roll and field of view, **Back** goes back to the start;
  - options: Hide the HUD, Hide subtitles, Hide the player character, Hide the partner (render-only: the game still
    has them), Freeze, Move speed (m/s), Mouse look (milliradians per pixel), Stick look (rad/s), Invert vertical look;
  - **Ctrl+P** / the button again ends it: subtitles, HUD and the player are given back in reverse order with the same
    switches, the hidden characters reappear, the view is the game's again and the freeze goes (if photo mode set it).
    It also ends by itself on a level load, a restart, loading, co-op, or when you untick the allow box. While it is on,
    teleport, quick jump and checkpoint loads say "Photo mode is on (turn it off first)". Photo mode is refused while
    noclip / fly is on (both use the same keys; turn noclip off first), and noclip ignores the keys while photo mode is on.
- **First person (experimental)**: tick **Allow first person (experimental)**, then **First person: on** (hotkey slot,
  not bound). The camera sits at the hero's head (the game's own head-bone query, so Nite Owl too), 0.06 m up and
  0.10 m forward, field of view 60, near clip 0.20 m, own head hidden. The game takes the camera back by itself during
  cutscenes, finisher / counter shots and other scripted cameras, paired moves and climbs, ragdoll, charge, the grappling
  hook, while it holds the player, and when the hero is down; first person comes back 0.3 s after that ends (the panel
  and the log say why).
  - One mode: **follow the game camera**. The add-on turns the view from the
    mouse (Mouse look slider) and turns the game's hidden exploration camera to the same heading every frame, so the hero
    walks where you look and nothing turns twice. Without the raw mouse (see below) left / right is the game's own camera
    turn instead. In fights and other cameras without the exploration camera the view follows the hero's facing.
    The settings-file keys of the earlier first-person modes are read and ignored.
  - Sliders: field of view, eye height, eye forward, near clip, smoothing, mouse / stick look, yaw limit; box Hide own head.
- **Mouse:** photo mode and first person read the mouse directly (DirectInput, shared with the game, in the
  background): the mouse's own counts, so Windows' pointer speed and acceleration no longer apply and nothing is lost.
  Read from code why the old way judders: while you play, the game reads the cursor, takes its distance from the window
  centre and puts the cursor back in the centre every frame (0x45C504); movement between the read and the re-centring is
  lost. Paused, the game does not re-centre, which is why mouse look through the cursor is smooth only while paused.
  The panel's "Mouse:" line says which way is in use; if DirectInput cannot start, the game's cursor movement is used
  instead. The "Mouse look" slider works on mouse counts, not accelerated pixels.
- The panel ends with one line: whether the camera hook runs, how many writes, put-backs, "other writer seen" (should
  stay 0), skipped cameras and head-bone fallbacks.

**Profile: backups and save editor** (section "Profile: backups and save editor")

Your profile is two files in `<game folder>\SaveData\Profile1\`: `PROGRESS.kpw` (levels
completed, last checkpoints, pickups, tutorials seen) and `SETTINGS.kpw` (options and controls). The game reads them
**once**, when you press Start on the title screen, and keeps them in memory. It writes `PROGRESS.kpw` at every
checkpoint and level end; `PROGRESS.kpw` is never saved at the main menu or on quit. `SETTINGS.kpw` is saved when you
leave the game's Options menu (also from the main menu) after changing something.

- **Where:** the add-on finds the folder next to the game (`..\..\SaveData\Profile1` from `Data\Engine`) and checks it
  against the path the game itself builds; the log says which one it used. If two different folders exist it does
  nothing and asks you to set `profile_dir=` in `watchmen_menu.ini` (section `[profile]`). If both profile files were
  deleted but backups made from that folder exist, the folder is still used, so you can restore a backup at the title
  screen (before you press Start; the panel says so).
- **Backups** go to `SaveData\watchmen_menu_backups\Profile1_YYYYMMDD_HHMMSS\` (both files and a `manifest.txt` with
  sizes, SHA-256, the reason and a one-line summary). One is made **automatically when the game starts** (skipped if
  nothing changed since the last one; box "Back up automatically when the game starts"), **before every edit** and
  **before every restore** (so every restore can be undone by restoring that backup). **Back up profile now** makes one
  any time. Nothing is ever deleted automatically: delete old backup folders in Explorer when you like (about 5 KB each),
  then press **Read the backups list again**.
- **Second backup location:** `SaveData` is inside the game folder, so uninstalling the game, Steam's "delete local
  content", a reinstall or deleting the game folder removes the profile and those backups together. Every backup is
  therefore also copied to `%LOCALAPPDATA%\WatchmenMenu\backups` (`backup_copy=1`, `backup_copy_dir=` for another
  folder, `backup_copy=0` to turn it off). The list shows both; a backup whose folder next to the profile is gone is
  listed "(only in the second location)" and can be restored from there. The panel says where the backups are.
- **The list** shows each backup newest first: date, reason, summary (for example
  `done R[7,8,9] N[7,8,9] C1[7,8,9] C2[] | cp 999/999/999/0 | pickups R 6/6 N 6/6 | p2 R 0/6 N 0/6 | tutorials 8`), and
  **OK**, **raw only** (a file in it does not parse: it can be restored only after a second warning) or **damaged**
  (cannot be restored). **Details** shows the manifest.
- **Restore...** asks which files (both / PROGRESS only / SETTINGS only) and shows what would change.
  - **At the title screen** (before you press Start): the files are replaced and the game reads them when you press Start.
  - **At the main menu:** the files are replaced, then the add-on asks the game to read them again with its own load
    command, and checks that the game's memory now equals the backup. If that cannot be checked, a red line tells you
    to **quit with the game's own Quit** (it does not save) and the restore is finished at the next start, before the
    game reads the profile. The same red line appears if a restore fails half-way (one file replaced, the other not).
  - **In a level:** refused. Use **Restore at next start** (in the same window): it only marks the backup (in
    `RESTORE_PENDING.txt`, with the state of your profile files at that moment); quit, start again, and the add-on
    restores it at the title screen. It does that **by itself only if the profile files are still as they were when you
    marked it** (or already hold the backup), it is not a raw restore, and it was not already started at an earlier start.
    Otherwise (for example the game saved a checkpoint after you marked it) it touches nothing and asks: a red line at
    the top of the window and in the Profile section, with **Run the pending restore now** and **Cancel the pending
    restore**.
- **Save editor (PROGRESS.kpw)**, at the **main menu**: tick or untick completed levels per save type (Rorschach,
  Nite Owl, co-op with Rorschach / Nite Owl as player 1), pick the last checkpoint per save type, lock or unlock the six
  upgrade pickups per hero (single player / co-op player 1, and co-op player 2), **Reset tutorials seen**, and the four
  counters the game keeps but Part 2 never uses. Nothing happens until **Review and apply...**: the window lists every
  change; **Apply** first makes a backup, then changes the game's memory and lets **the game save PROGRESS.kpw itself**
  (its own save, as at a checkpoint). The add-on then reads the file back and checks it holds exactly your changes.
  Every change gets a log line.
  - The editor works only if your current `PROGRESS.kpw` reads back byte for byte (the real profile tested offline does); otherwise it
    stays off and says why. It is off in levels, while the game saves, and while a restore is pending.
  - If the game has unsaved progress (a pickup since the last checkpoint), the panel says so; saving the edit saves that too.
  - If the game's memory looks like a new profile while the file has progress (the game could not read the file at
    start), the editor is off: use Restore.
  - **Test: let the game save now without changes** (for the test checklist): the game saves its memory as it is and the
    log says whether the file came out byte-identical.
  - **File mode at the title screen** (box, off by default; `editor_file_mode=1`): edits the file itself before the game
    reads it (for the case where the game's own save from the main menu does not work).
- **Show SETTINGS.kpw (read only):** the 22 settings (brightness, volumes, subtitles, sensitivities, controller names,
  button map size, camera lists). Settings are changed in the game's own menu.
- How the add-on writes a file: a new file next to it (`.wmnew`), flushed to disk, read back and compared, then renamed
  over the old one in one step, then read back again. A crash in the middle leaves the old file as it was. If the last
  read-back fails (another program holds the new file), the message says the file WAS replaced but could not be
  checked. It only works while the game is not saving or loading the profile, and it never keeps a profile file open
  (the game would otherwise lose a save).
- **Last checkpoint** (save editor): the game only uses it while Bordello is not complete for that save type (the panel
  marks it "not used" otherwise), raises it only in the last level you can play and only to a higher number, and level
  select resumes a level at it when it belongs to that level. The panel warns when a choice would stop the game saving
  checkpoints of your current level, or resumes an earlier level.

**Bordello: restore content (dominatrices instead of gimps, Dominatrix_3, eyelashes) – applies on next level load** (one checkbox, three parts):
1. **Dominatrix_3**: if the files in `Data\Engine\watchmen_menu_data\` are there and pass every check, the game loads the Bordello level from them instead of game.naz.
   - **It switches only at the main menu.** Tick or untick the box inside a level and the panel shows a yellow line ("Dominatrix_3: applies after you return to the main menu …" / "off after you return to the main menu …"); every Bordello load until then (replay chapter, checkpoint restart, dying and continuing) keeps the files the level was loaded from. Back at the main menu the log says "Dominatrix_3: main menu: the Bordello box change applies now; the next Bordello load uses …". The reason: in the game, a Bordello loaded from game.naz, the box ticked, then "replay chapter" never finished loading; the same switch through the main menu works. While the D3 files wait, a Bordello load gets the in-memory gimp → dominatrix patch of part 2.
   - This Bordello has the gimp → dominatrix change and the three silenced tracks built in, plus Dominatrix_3 (brown Twilight-Lady hair, regular white body skin; exactly the July build).
   - She shows up by the game's normal rotation, so not in every fight.
   - The menu **never writes** these files or any game file. It only reads them.
   - Within one level load the game always gets the header and the stream of the SAME Bordello build, even if it re-opens the header after a box change. Such a re-open is logged as a warning. The Bordello file hook costs almost nothing for the thousands of other files a level loads (it looks at a file's size first).
2. **If those files are missing or fail a check**, the menu patches the gimps into dominatrices in memory while the level loads. The log says why the files were not used.
3. **Eyelashes**: four female heads store their lash texture coordinates in an empty corner of the lash texture, so the lashes never show. The menu fixes them in memory as each head loads. This works in every level: Bordello has 4 such heads and the Nightclub 1.
   - The coordinates are exactly Twilight Lady's own (the generic lash texture is the same painting as hers, at a quarter of the size).
   - **Soft eyelash edges** (sub-box, on by default; acts only while the Bordello box is ticked): the generic lash texture is drawn "all or nothing" (a pixel is either fully dark or not drawn at all) and only from the front. That is what makes the lashes look like hard, heavy strips. Twilight Lady's lashes use the same painting but are drawn blended (soft edges) and from both sides. With the sub-box, the menu gives the generic lash sheet her three drawing settings while it is in use. Unticking (or unticking Bordello) puts the original settings back. The panel line says how many lash sheets are drawn soft right now.
   - An eyelash buffer that matches neither table is logged as a warning once per session; later ones are counted.

**Allow variants Dominatrix_11 .. _20** (sub-box, on by default): unticked, enemies get only Dominatrix_1 .. _10 from
Bordello data that has members 11 .. 20; applies to enemies spawned from then on.

The Bordello section shows:
- **Last Bordello load**: "Dominatrix_3 block pair", "original blocks + in-memory patch applied", "original blocks (in-memory patch: already present / refused / not installed)", or "off" (the box was unticked when the level loaded). Loads are tracked from the first time you tick the box in a session.
- **Dominatrix_3 files**: OK, or why not.
- How many times the game opened the Bordello files.
- The **Enemies file** and **Sound file** lines. With the Dominatrix_3 files these say "block already contains the Bordello change". That is expected, not an error.
- The eyelash counter and the **Soft eyelash edges** line.
- A **yellow line** when the Dominatrix_3 files are the 0.1.2 or 0.1.3 build: "these Dominatrix_3 files cut Dominatrix_5's skin settings (white hands); install the 0.1.4 watchmen_menu_data". They still load. Those builds cut the Bordello dominatrix file into fixed-size pieces, and one cut fell inside Dominatrix_5's skin settings; the game reads a setting only up to the cut, so her "dark skin on the hands" part was lost. The 0.1.4 data cuts only between settings.

**Skin check** (button, read only; it changes nothing in the game):
- Press it in a level. For every dominatrix the game has active it writes lines starting with `SKIN` to `watchmen_menu.log`:
  - where she stands, which outfit she wears (her model list, for example "Dominatrix_Suits2 + Fimale_BootsMid_Belted + Dominatrix_Glove1 + GoGoBlack_HairAfro") and which Dominatrix_N of the game's list has exactly that outfit;
  - her head: the head model number (23 = the dark afro face, 24 = the tan face, others = white faces), taken from the head she actually wears. The textures listed after the head name are only what her face model's table contains; they do not decide the head type.
  - her **skin description**: the length of the skin settings the game stored for her, compared with her Dominatrix_N's and with the game's data (909 characters for Dominatrix_5 / 7 / 10, 561 for the others), and whether it ends properly. A cut one gets "=> TRUNCATED SKIN DESCRIPTION" and the reason;
  - every body-skin part (the meshes that use `FemaleSkinBody_White.bmp`): which skin sheet the game assigned ("Black" = dark skin, "Sheet0" = the default white skin) and which sheet each body part is actually drawn with;
  - a line "=> DARK HEAD WITH A NON-BLACK BODY" for every dominatrix that has the problem, or "=> DARK HEAD, BODY SHEET UNKNOWN" when a body part of a dark-headed dominatrix is drawn with no skin sheet at all (or with something the check does not recognise).
- The last line is a summary, also shown under the button: how many dominatrices, how many with a dark head, and how many of those have a white body sheet in the table, are drawn with one, or are drawn with no/unknown body sheet; and how many have a truncated skin description.
- If something in memory does not look the way the game's code builds it, that dominatrix is listed as "REFUSED, unexpected layout" and left out of the counts.

**Repair dark bodies: not offered.** The panel says so in one line. A box that switches such a dominatrix's body to the dark skin cannot work as a simple change: the game draws each body part with its own copy of the skin choice, made when the character is put together, and does not look at the list the box would change again until it rebuilds her. So only the Skin check is included.

There is also a **Verify Dominatrix_3 files (SHA-256)** button. It checks both files against the manifest in the background (a second or two). It is optional: the size and header checks already run the first time the box is ticked in a session.

**Log** (always on for actions and errors): `Data\Engine\watchmen_menu.log`. Tick "Write a status line every second"
for a line per second. The status record is 8 lines, one per group (STATUS mode= / dmg= / noatk= / cam / ov / phys /
ai / sound), with the speed, combat, mood, unlock, stats, scene, checkpoint and hotkey fields, so nothing is cut off.

**Switch everything off** (button): turns off every box (combat sliders back to x1; also "Also keep health full",
"Allow quick jump", "Also tell the camera" and the save editor's "File mode at the title screen") and puts the game's
own values back. These stay as they are: "Write a status line every second", "Back up automatically when the game
starts" (a safety feature), the second backup location and "Show SETTINGS.kpw" (read only). It is saved too: saved settings still waiting to be applied are dropped, so nothing comes back.

**Send logs (make a report folder)** (button at the top of the window, the same button in the Log section
next to "Write one status line now", and a hotkey slot that is not bound until you set one)
- What it does, in order: writes one fresh `STATUS` line to the log (so the report has the state of that moment), then
  on its own background thread (the game does not wait) makes `Data\Engine\watchmen_menu_reports\YYYYMMDD_HHMMSS\`
  (`_2`, `_3` ... if that name exists) and copies into it: `watchmen_menu.log`, `ReShade.log`, `ReShade.ini`,
  `ReShadePreset.ini` (and the preset `ReShade.ini` names, if another one inside the game folder; one elsewhere on
  your PC is only named), `watchmen_menu.ini`, the `watchmen_menu_data` `manifest.txt`, the **newest two** crash dumps
  `KapowMulti*.dmp` in `Data\Engine` (by date; one over 200 MB is skipped with a note; older ones are only listed with
  size and date) and `SaveData\Profile1\PROGRESS.kpw` / `SETTINGS.kpw` (as `Profile1_PROGRESS.kpw` /
  `Profile1_SETTINGS.kpw`). Block files and `game.naz` are never copied.
- **Disk space:** a report is small (logs and settings, KB to a few MB) plus the crash dumps it copies (up to 200 MB
  each, at most two). Before each copy it checks the free space of the drive: it keeps at least 256 MB free, and for
  crash dumps 10% of the drive (at least 1 GB, at most 5 GB), so the game can always save. A copy that does not fit is
  skipped and `REPORT.txt` says why (with the free space it saw). If the disk fills up anyway, the report removes its
  own crash dump copies again.
- **The profile files** and `watchmen_menu.ini` are read on the game's own thread, at a moment the game is not saving
  (KB, no noticeable pause), so the copy is never a half-written save. If the game is saving when you press, the
  report waits until it has finished (at most 5 s; the button says **working...**).
- **`REPORT.txt`** (plain text): date and time; the add-on's version and SHA-256; the exe path, SHA-256 and the build
  check result; the ReShade version (from the first line of `ReShade.log`); every file in `Data\Engine` with size and
  time, and SHA-256 for the `.dll`, `.addon32` and `.exe` files and everything in `watchmen_menu_data` (the two
  Dominatrix_3 block files take the values of "Verify Dominatrix_3 files" if you ran it in this session, otherwise each
  report reads them, about 140 MB; the panel shows how far it is); every option that is on (boxes, sliders not at their
  default, hotkeys you changed); game mode, level and last checkpoint; which code patches are installed; the counters
  (enemy mood, rage / charge, session stats, eyelashes, soft eyelash edges, Dominatrix_3); the last 20 WARN / ERROR lines of the log; and
  what was copied, missing or skipped, with the reason.
- While it runs the button says **working...** and is greyed out (one report at a time). Then the top of the window
  shows **Report saved: <folder>** (yellow "Report saved with problems" if a file could not be read or the disk is
  full; the details are in `REPORT.txt` and the log) with two buttons: **Open folder** (opens it in Explorer, only when
  you press it) and **Copy path** (the folder's path to the clipboard). The log gets the same line.
- It only reads: files are opened read-only with sharing (so `ReShade.log`, which ReShade keeps open while the game
  runs, still copies), nothing is moved or deleted, and nothing is written outside the new report folder. The reports
  stay until you delete them (each is small, plus the crash dumps it copied). The work runs at low priority
  (Windows "background mode"), so the game should not stutter.
- **Privacy:** `REPORT.txt` and the copied files contain full folder paths (the add-on, the game, the profile folder,
  `profile_dir=` / `backup_copy_dir=` if you set them); a path under `C:\Users\...` shows your Windows user name. If the
  add-on is not in `Data\Engine`, the file list of its folder is included too. A crash dump holds a copy of the game's
  memory at the moment of the crash. Look through the folder and delete anything you do not want to share before you
  zip it.
- With an unsupported exe (the red "Unsupported build" line) the button is there too; the report then says why the
  menu is inactive and has no game state.

**World overlays** (section World overlays). Everything is off until you tick it. Read only: nothing in
the game is changed, except by the two boxes marked experimental.
- Where things go on screen comes from the game's own renderer: every frame it keeps the camera's view, projection and
  view x projection matrices in its render object (read from code). The add-on reads them once per frame, checks that
  they agree (view x projection = the stored product, a left-handed perspective, exactly one camera) and projects a point
  the way the game's own lens-flare code does. When anything does not check out, and in the main menu, while loading, in
  a movie or the pause branch, or in photo mode, the overlays hide; the panel says why ("Camera: hidden (...)").
- **Draw while the ReShade menu is closed (experimental)**: without it the overlays show only while this menu is open
  (ReShade runs an add-on's window only then). With it the add-on also registers an "OSD" overlay and ReShade's overlay
  event; which of the two ReShade runs with the menu closed is not known yet. The panel line "Drawing while the menu is
  closed: OSD yes / no, event yes / no" and the probe ov_callbacks tell; if neither runs, a yellow line says so.
- **Health bars over characters**: a bar above every active character (60 x 6 px, smaller far away; green above 50 %,
  yellow above 25 %, red below; a dead character's bar goes after 1.5 s). Sub-boxes: **also the heroes** (on), **also your
  own hero** (off), **numbers under the bar** (off). The bar sits 0.35 m above the AI's eye point (about 1.6 m above the
  feet); a character without one uses the feet + 1.8 m. Characters the game has switched off (far away) get no bar.
  Nothing farther than 60 m.
- **Floating damage numbers**: each hit shows the health actually lost (overkill not counted), rising 0.6 m and fading
  within 1.2 s. White: your hits; light blue: the partner's; red: hits on the heroes (sub-box, on); yellow: knockouts
  ("KO"); grey: enemies hurting enemies, falls, fire (sub-box, off). It uses the session-stats hook on the end of
  DecreaseHealth (installed the first time either box is ticked); the session-stats counters still count only while
  their own box is ticked.
- **NPC info**: a label over the nearest characters within the radius (3..60 m, default 15; at most 1..32, default 12).
  Compact: type and body variant ("DOMINATRICE  Dominatrix_5"), then "HP a/b", the state of mind (PASSIVE / AGGRESSIVE)
  and the AI state (ATTACKING red, CHASING orange, IDLING grey, ...), with INV / DMG-LOCK tags. **Full** adds the current
  behaviour, the attack target, stun time, LOD level, physics state, and the animation (state id, its name when the game
  keeps one, play position, weight, loop). The AI state is the enemy's last decision (the game decides again every
  0.06 - 0.16 s). Sub-boxes: also the heroes, also characters the game has switched off. **NPC list** (inside the
  section): the same characters as a table with their addresses (for the probes).
- **Engine statistics** (top-left): frame rate and time, triangles, vertices, draw batches, lights (visible / casting
  shadows), the WaitForPhys / Main sim / Cloth sim times and the PhysX counters (actors, joints, pairs, contacts, ...),
  read every frame from the values the game's own statistics console prints. Read only.
- **Show the game's hidden statistics overlay (experimental)**: the game has a statistics console that nothing in the
  retail game switches on (read from code: only its constructor writes the page). This box sets its page (1 performance,
  2 memory, 3 sound and PhysX, 4 log box); unticking or Switch everything off sets it back to 0. If your
  `local_config.txt` has `gfxconsole = false` the add-on says so and writes nothing. Session only. Whether the page
  actually shows on screen is not known yet (please look). The game draws pages 2 to 4 through objects it never checks
  (read from code: page 2 the game's memory heaps, page 3 the sound system, page 4 the sound system and the console's text
  box), so a page whose object is missing (for example when audio failed to start) is refused with the reason and not
  written.
- Hotkey slot **overlays** (not bound): hide / show every world overlay for this session (the boxes stay as they are).

**Physics: bring enemies, bodies, gun, fly** (its own section). Everything is off until you press or tick it.
The first line says which PhysX the game loaded: "PhysXCore 2.8.1.6 ... (the known 2.8.1.6 layout)" is the build the
add-on was checked against (read from the game's own PhysXCore.dll; every function slot the add-on uses is compared
with it). Another build shows a yellow line: then reading still works but nothing is written, unless you tick **Allow
physics writes on an unknown PhysX build (experimental)** (session only; run the phys_layer probe and send logs first).
- **Bring enemies to me** (button; hotkey slot `bring_enemies`, not bound): every enemy that is already fighting
  (**Only enemies already fighting**, on; untick it to bring the others too), farther than 4 m, up to **Max enemies**
  (12; 1..24), nearest first, is moved by the game's own teleport command (the one 109 level triggers use on enemies)
  onto a spot where **you** stood during the last 2 minutes: the add-on remembers a spot every 1.5 m while you walk on
  the ground (same capsule size for every character, so where you stood, an enemy can stand). Spots are at least 1.5 m
  from you and from each other, in the same level and well above the level's kill floor. Bosses, the partner, enemies
  in a ragdoll / animation / on the grapple and enemies within 4 m stay where they are. The log line says how many came
  and why the others did not ("... 2 no free spot - walk around a bit so the add-on learns more standing spots"). An
  enemy that ends up below the level and is still alive after 1 s is put back where it was. "Standing spots known: N"
  shows how many spots there are; a teleport, a checkpoint load or another level clears them.
- **Keep dead bodies as ragdolls (experimental)**: the game freezes a dead body's ragdoll 3 s after it comes to rest
  (30 s at most, at once when 16 other enemies are nearer: read from code, CharacterRoot.StateDead). This box changes
  three small spots in that countdown (10 bytes, each spot checked byte for byte first; all three or none; put back when
  you untick, on Switch everything off and when the add-on unloads), so the bodies stay physical. Bodies that fall out of
  the level still go. The add-on then does two things the game would have done at the freeze, 3 s after the death and
  once the whole body is limp: it takes each dead body out of the game's
  "16 nearest enemies" list (otherwise living enemies farther away would turn into placeholders), and it sends the game's
  own "character subsystems deleting" event, so trigger volumes still notice the body has gone. At the same moment
  it switches the body's AI brain off the way the game does (CharacterAIBrain.command_deactivate), so the body gives back its
  place in the level's AI pool of 34 (otherwise kept bodies fill it and later enemies stand idle); before that it switches the
  brain node off, as the game does, so nothing puts it back. If the switch-off fails for 16 kept bodies, the game's own
  countdown runs again for 35 s and the bodies freeze as usual. It prevents the stall; enemies that already went idle in that
  level stay idle until a checkpoint restart. Costs CPU for every body
  near you (phys_corpses measures it). A summary line every 30 s.
  - **Sweep guard** (installed with this box): an attack that touches a kept body the game has already torn down
    is ignored instead of crashing the game; the panel and the summary line count those.
- **Keep dead bodies when the game tidies up an area (experimental)**: Part 2 has no dead-body count limit (the only
  limit in the code belongs to a spawner no Part 2 level uses: read from the level data); bodies vanish when a level
  trigger switches their area off (177 such triggers). This box changes one jump (6 bytes) so a dead character keeps
  its body then. More bodies stay in memory (phys_corpses logs the process memory).
- **Allow moving dead bodies (experimental)** enables **Bring bodies to me** and **Stack bodies here** (hotkey slots
  `bring_bodies`, `stack_bodies`): every dead body that still has its ragdoll (see the box above; a frozen body has no
  physics left and is counted, not moved), up to 64 per press, the farthest first, is moved as a whole (every bone by the same offset) onto your
  standing spots, or piled 0.5 m, 0.95 m, ... above one spot about 2.5 m from you (each column only as high as fits
  under the ceiling above it, then the next column on a ring around the spot); its speed is set to 0 and it wakes up,
  so the pile settles (dead bodies collide with each other and the world). The body's own node (the character's
  position, which the game stops updating once the ragdoll goes limp) moves with it, and is put under the body when it is
  more than 2 m away; the log line ends "Their own nodes moved too: N (...)".
- **Kick dead bodies when you walk into them (experimental)** (strength x0.5 .. x3): the game lets you walk through dead
  bodies (their collision group and masks exclude the hero's capsule; props are already pushed by the game itself).
  With this box a body part within 0.55 m of your capsule (and within 1 m above or below) gets a push away from you,
  stronger when you walk into it, at most every 0.15 s per body. It watches the bodies nearest you (about 15).
- **Physics gun (experimental)** (hotkey slots `gun_grab`, `gun_throw`, `gun_turn_left`, `gun_turn_right`,
  `gun_tilt_up`, `gun_tilt_down`, `gun_closer`, `gun_farther`; **Throw speed** 5..40 m/s, 20; **Also living
  enemies on the floor**, off): **Gun: grab** looks along the camera for the first dead body or prop (never a capsule,
  never your own body; at most 400 kg, 30 m, and not through a wall), then holds it in front of the camera (1.5 .. 8 m,
  the distance it had) by setting its speed every frame (at most 25 m/s; all bones of a body together). **Gun: drop**
  lets go, **Gun: throw** throws it along the view. It drops by itself after 30 s, when it stays more than 12 m behind for
  0.5 s, or when anything about the body changes.
  - **In photo mode**: the gun works from the photo camera; **left click** grabs / drops, **right click** throws,
    and a small crosshair marks the screen centre (the HUD is hidden). With Freeze on (photo mode's or the menu's), the game's
    physics does not run, so the gun moves the held body to the hold point in one piece (its pose stays as it was) and a throw
    starts when the game runs again.
  - **Turning and distance**: **Turn left / right** (about the vertical), **Tilt up / down** (the side facing you goes up
    or down), **Closer / Farther**, 15 degrees or 0.5 m per press. In photo mode hold the **middle mouse button**: the mouse turns
    the held body, **Q / E** roll it, **W / S** change the distance, and the camera stays still. After the first turn the body keeps
    the orientation you gave it until you let go (a ragdoll turns as one piece; its joints still bend). With Freeze on, every bone
    body is turned in place.
- **Allow noclip / fly (experimental)** enables **Noclip / fly: on / off** (hotkey slot `fly`). **Through walls**: your
  capsule's gravity, motion and collision are switched off with the game's PhysX flags (only those not already set) and
  the add-on moves it: W A S D along the camera, **R** up, **C** down, Shift x3, **Fly speed** 2..30 m/s (8); never below
  the level's kill floor. **Fly, walls stop me**: only gravity off and your speed set from the keys. Turning noclip off
  inside a wall (the level's static shapes in the world groups 0 and 5, the ones your capsule walks against) first moves you
  back to the last free spot it passed (4 checked per second); with none known it stays on
  and says "You are inside a wall". The same check runs when noclip is turned off for you (Switch everything off, the
  Allow box unticked, the level not usable): with no free spot known it stays on ("Noclip stays on: ...") and turns off
  by itself as soon as you have flown out of the wall. It stops by itself (flags back) if the game moves you (a scripted teleport), in a
  ragdoll, paired move or animation, on death or a level change. While you fly through walls, trigger volumes do not see
  you (no checkpoints, doors or kill volumes until you land); enemies can still hit you. The R / C keys can be changed in
  `watchmen_menu.ini` (`fly_up`, `fly_down`: Windows key codes, 82 = R, 67 = C).
- Real collision between you and dead bodies is not built: it needs a value only a probe can read (phys_collision).

**AI and heroes: practice, dance, clear room, hero speed, swap, weapons, scenes** (its own section).
Everything is off until you tick or press it. Engine commands are the game's own, sent right after the game's update
(the teleport's hook); nothing is sent while a level loads.
- **Practice mode: enemies stand still and take hits (experimental)** (session only; hotkey slot `practice`, not bound):
  every enemy in the active area is paused with the game's own AI pause (the one its scripted walk-ins and climb scenes
  use: first "keep your heading, speed 0", then "pause the behaviours"). Paused enemies still react to hits, fall down
  and get up, but they do not walk, attack, block, dodge or counter: a small hook at the start of the enemies' "react to
  an attack" function (6 bytes, checked byte for byte first, installed the first time, put back at unload) skips their
  block / dodge / counter reaction, and the never-attack gates refuse their attack starts (only theirs: the mood you
  chose stays for everyone else). **Keep dummies at full health** (on) refills them every frame; **Dummies can't be
  knocked out (falls out of the level still kill)** (on) sets their minimum health to 1, except below the level's kill
  floor. Bosses (Twilight Lady, the Underboss) are never paused; enemies a level script is moving (forced states) are
  skipped, and a dummy the level later takes over is handed back. An enemy the game had already paused stays paused when
  practice lets it go (logged once when it is taken), unless the game switched its AI back on meanwhile (then the
  release switches it on too; logged). Not in the Tutorial. Untick: the AI goes back on.
  Status: "Practice: N enemies paused, M skipped (script), react refused X, attack starts refused Y."
- **Make enemies dance (experimental)** (box **Allow dance / taunt commands (experimental)**; **Move**, **Radius** 3..40 m,
  **Dance!**, **Stop dancing**, **Taunt (your hero)**): enemies within the radius are paused like practice dummies and
  play the chosen move with the game's own "force this animation" command; when the move ends they start it again. Moves
  with an animation id only: the five **Twilight taunts** (Bordello dominatrices and Twilight Lady only; others beckon
  instead), **Beckon** (every class), **Fighting stance**, or **Mixed** (each enemy one of its own). **Stop dancing**:
  back to the fighting stance, the AI on again (dummies stay paused while practice is on). **Taunt (your hero)**: your
  hero beckons once. Fidgets and other gestures without an id need probe ai_anim_tree first.
  - **Cage dances**: **Cage dance C** (88 s), **D** (30 s) and **B** (22 s), the NightClub cage dancers' clips, for the
    dominatrices. They exist only in Bordello data that adds them (its manifest says `dance_states=64,65,66`); the panel says
    whether the running level's data has them, and without it a dominatrix beckons instead. With the data, **Mixed** includes them.
  - **Random choices**: **Random: any move**, **Random cage dance** and **Random idle / fidget**: every dancing enemy picks
    its own move and a new one each time its move ends (the fighting stance and Beckon, which loop, after 8 s). The idle / fidget
    moves are 26 dominatrix idles, fidgets and gestures that Bordello data with the dancer content adds as moves (`fidget_states=90-115`);
    without that data the fighting stance is used.
- **Animation classes (level data)**: which enemy types the current level places, their animation class (Enemy01,
  Enemy04, EnemyBig, the heroes), how many animation states it has and from which skeletons (read from the level data).
- **Clear the room (experimental)** (box **Allow clearing the room (experimental)**; **Radius** 5..100 m (30) or **Whole
  level**; **Knock out enemies near me** asks first, Cancel selected; hotkey slot `clear_room`: press twice within 2 s):
  every non-boss enemy in range gets the game's own kill (exactly what a kill volume or a spawner's Kill does: a damage
  of 100000 without an attacker), so death, ragdoll, the encounter's "all dead" actions and doors run as for any kill.
  Left alone and counted: enemies the level keeps alive (minimum health), protected enemies (invulnerable), enemies in a
  counter / throw / grab (tried again for 3 s), enemies out of range. Log "Clear room: N knocked out, ...".
- **Reset fight (reload the last checkpoint)**: the game has no way to bring an encounter back (dead enemies are
  removed, the encounter's actions fire once), so this reloads the last checkpoint after a confirmation, exactly like
  "Restart at last checkpoint".
- **Change hero speed (not game speed)** (saved; **Hero speed** 0.50x .. 1.50x, buttons 0.75x / 1x / 1.25x / 1.5x, **Also
  the AI partner**; hotkey slot `hero_speed`): the game's own per-character speed value (the fast thugs use 1.2): your
  hero's animations play faster or slower and he runs accordingly; enemies and the game clock are unchanged. Combos and
  counters get faster too. The game limits running to about 7 m/s per direction. Untick: back to his own value.
- **Swap heroes (experimental)** (box **Allow swapping heroes (experimental)**; **Play as Nite Owl** / **Play as
  Rorschach**; hotkey slot `swap_heroes`; single player only): you take over your partner with the game's own player
  binding (the one the game uses at level start), and the hero you leave becomes the AI partner. The game mode stays,
  so your save and the game's "player died" restart stay your original hero's: both heroes are invulnerable while
  swapped. Your own Invulnerable boxes are not changed for that (they say "On anyway while the heroes are swapped"), so
  the settings file never stores the swap's invulnerability. Refused in co-op, after the versus fight began, in a
  cutscene, in a paired move, when a hero is busy, and with the partner farther than 30 m. If the game does not take the
  new binding within 1 s, the original one is restored. A level reload or checkpoint restart binds the original hero
  again (and ends the protection). Switch everything off swaps back: if that is refused at the moment (partner far away,
  a hero in a move, a menu open, photo mode still ending) it is retried twice a second until it works or the level
  changes, with a yellow line at the top of the window ("the swap back to ... is pending; waiting: ..."); after 3 failed
  attempts it gives up and says so.
- **Weapons (experimental)** (box **Allow hero weapons (experimental)**; **Take the nearest enemy's weapon**, **Drop my
  weapon**, **My weapon never breaks**): Rorschach only, with the steps of the game's own disarm move: the nearest armed
  enemy within 4 m drops the weapon and Rorschach picks it up. Nite Owl has no weapon moves in this game (no pickup and
  no weapon attacks in his animations; read from the data). The panel lists the weapons the current level hands out. Take and
  spawn need Rorschach standing; a drop also works while he moves, but not during a paired move or a cutscene / scripted hold.
  - **Spawn a weapon**: **Weapon** lists the weapons this level's enemies can be given (one hand / two hands);
    **Spawn it in my hands** has the game make a new one, the way it arms its enemies, on the nearest enemy that carries that
    kind, and Rorschach takes it at once.
- **Let me skip every camera scene (experimental)** (saved as `[ai] skip_tours`): camera scenes that hold you (ladders,
  lift gates, door reveals; in Bordello 75 of 98 are marked unskippable) become skippable with the game's own skip
  button; a skipped scene still unlocks you and runs its end action. The scene's flag goes back when it ends, on untick
  and on Switch everything off. Movies are not changed (they only wait for the next level to load).

**Sound** (its own section, after Session stats; quick toggle **Music off**)
- **Music off**, **Effects off**, **Voice off**, each with a **level** slider (0..1; greyed out while its box is ticked),
  **All game sound off** (the three boxes) and **Sound back to normal** (boxes off, levels 1). Saved in `[sound]`. Hotkey
  slots `music` (Music off / on) and `all_sound` (game sound off / on: if any is off, all on; else all off), not bound.
- How: right after the game's update the add-on sends the game's own SoundCtrl command for that category
  (`command_set_music_volume` / `_effects_` / `_voice_`) with a factor (0 = off, else the level). It is the same command
  the game's Options menu sends after it has stored your Options volume, but the add-on never stores anything: your
  Options volumes and `SETTINGS.kpw` stay as they are (the game marks the settings for saving only in the Options path,
  which the add-on does not use; read from code). The factor multiplies your Options volume for that category's groups
  (music: 2 groups, effects: 3, voice: 3). The game itself writes 1.0 there when it reloads its settings and every frame
  while its audio options are open: the add-on then applies your choice again after 1 s (at most every 3 s; logged once
  "the game reset the music level ... applying 0 % again") and, if that happens 3 times within 10 s, waits 15 s ("paused
  while the game's audio options are open").
- The next frame checks the result and logs it, e.g. "Sound: music off (SoundCtrl factor 0.00; music groups 0.00 / 0.00;
  your Options volume 0.80 is unchanged and nothing is saved).". The panel shows "Sound: music 0 % (Options 80 %), ...".
- Not offered: a **master volume** box. The master factor is the game's own fade channel (level fades, scene starts,
  movies rewrite it; read from code), so a master mute would be undone at every fade. "All game sound off" covers it.
  Videos (Bink) take their volume from your Options master value, so they keep their sound.
- Refused (the status line says why): the sound code differs from the known exe (checked byte for byte at start-up), no
  SoundCtrl yet, the SoundLib's member is not a SoundCtrl, GameStateCtrl / SettingsState not found, a level loading.

**Mouse sensitivity** (its own section, after Sound)
- **Change mouse camera sensitivity**, then one row per axis: **Horizontal** x0.10 .. x8.00 and **Vertical**
  x0.10 .. x32.00, each with buttons x0.5 / x1 / x1.5 / x2 / x3 / x5 (a button also ticks the box; x1 = the game's own speed on
  that axis), and **Invert vertical**. Saved in `[mouse]` (`on=0`, `multiplier=1.00` = horizontal, `vertical_total=1.00`,
  `invert_vertical=0`). An older `vertical=` key (a factor on top of the multiplier) is read once as
  `vertical_total` = multiplier x vertical, the same speed as before (logged).
- The game has one number for both axes, so the horizontal multiplier goes into that number and the vertical row needs a
  5-byte code patch at 0x763482, where the game negates the mouse y and multiplies it by the sensitivity: a call to the
  add-on's 4-instruction routine that does the same two steps and one more multiply, by vertical / horizontal (equal rows and
  not inverted = the game's own result, bit for bit). It goes in the first time the rows differ or Invert is ticked (logged),
  the original bytes are checked first, and it is put back when the game closes.
- How (read from code): every frame the game multiplies the mouse movement by one number (SettingsState +0x34) before
  it turns it into camera movement; its Options slider 0..10 only sets that number, (setting / 10) x 0.049 + 0.001, so
  0.0059 at 1, 0.0255 at 5 and 0.0500 at 10. While ticked, the add-on writes the game's number for your Options setting x
  the multiplier, and again whenever the game writes its own (you move the Options slider, the settings reload): x2 on
  Options 10 is twice the game's fastest. Unticked or "Switch everything off": the game's own number back at the next
  frame; the multiplier is kept.
- Your Options setting and `SETTINGS.kpw` are not changed (the game recomputes the number from your Options setting when
  it reads SETTINGS.kpw). Pads and the keyboard camera are not affected.
- The panel shows "Mouse: x2.00 on Options 5 = 0.0510 (the game's own 0.0255; like Options 10.2 of 10).". Refused (the
  status line says why): the code differs from the known exe (four code sites and the game's two conversion constants,
  checked at start-up), GameStateCtrl / SettingsState not found, a level loading.

**Crash and hang logger** (always on)
- A crash writes one line to watchmen_menu.log that starts "CRASH" (or "CRASH?" for the first sign of it): the error, where
  it happened (module and offset), which add-on step was running, the registers and the code addresses on the stack. The
  crash that ends the game ("CRASH (unhandled)") then writes `watchmen_menu_crash.dmp` next to the log and a second line
  with the result. Send both with the logs.
- If the game stops showing frames for 20 s (a hang), one "HANG?" line says where the game is stuck and whether the game's
  update still runs, then `watchmen_menu_hang.dmp` is written (second line); "HANG? cleared" follows if it recovers (a very
  long load can also cause the line). Alt-tab, a message box or video, the main menu and quitting are not taken for a hang
  (one INFO line, no dump).
- Neither changes how the game handles the error.

**ReShade compatibility** (its own section, after Settings file)
- **Run ReShade self-test** (read only; about 2 s): counts 120 frames, then writes
  `Data\Engine\watchmen_menu_reports\reshade_selftest_<date>_<time>.txt` and shows a summary (green / yellow / red):
  - **Environment**: ReShade version and module, base path, API (d3d9), GPU / driver, back buffer and window, the game's
    device creation flags and present parameters against what the game's code sets (X8R8G8B8, 1 back buffer, DISCARD, no
    automatic depth buffer, no MSAA, flags 0x50; "differs:" lines otherwise), effects on / off and the preset.
  - **Configuration**: the ReShade.ini values that matter here ([GENERAL], [INPUT], [SCREENSHOT], [DEPTH], [ADDON]) and
    whether Generic Depth is enabled.
  - **Preprocessor definitions**: RESHADE_DEPTH_INPUT_IS_REVERSED / _UPSIDE_DOWN / _LOGARITHMIC (this game needs 0 / 0 / 0)
    and RESHADE_DEPTH_LINEARIZATION_FAR_PLANE: the camera's far / near (default 1000 / 0.05 = **20000**; the measured
    ReShade.ini has 1000.0); one "Advice:" line per value that does not fit.
  - **Effects and techniques** by effect file, how many are enabled, the `.fx` files on disk without a technique; **compile
    and load errors** from ReShade.log (this session only): "Compiled: N ok, N with warnings, N FAILED" with the first
    error lines of each failed effect.
  - **Depth buffers**: every depth-stencil buffer the game made (the add-on listens from the moment it loads, before the
    game creates its device) with size, format, binds / clears / draws per frame and Generic Depth's aspect test; which
    one the effects get (the DEPTH binding) and the verdict "Depth: bound (1920x1080 INTZ, N draws/frame)" or "Depth:
    missing (why)". Expected here: the 1920x1080 buffer, as INTZ.
  - **CPU time per technique** (and in total), the **screenshot** capture statistics ("capture works (mean luma N)" or
    "capture returned a black image"), the last **input test** result.
  - **Also sample the depth buffer (experimental: draws one tiny 16x16 pass for one frame)** (session only, off): on the
    60th frame it reads 256 depth values from the buffer the effects get, with its own small render target, saving and
    restoring the device state the way ReShade itself does: "Depth sample: real (min .. max, N distinct, a m .. b m)",
    "flat at 1.000000 (cleared to far)" (then try Generic Depth's "Copy depth buffer before clear operations") or
    "missing (why)". The 16x16 values are in the report.
  - **Also time techniques on the GPU (experimental)** (session only, off): GPU timestamps per technique.
  - **Also save one test screenshot** (session only, off): asks ReShade for one screenshot and reports the file it wrote.
- **Input test: hold W for 3 seconds** (press, then hold W while this window is open): compares ReShade's key state with
  the game's own DirectInput keyboard state. Expected "Input: blocked" (ReShade keeps keys from the game while its window
  is open; with InputProcessing=2). "NOT blocked: the game saw W in N of M frames" means Rorschach would walk while you
  type in the menu. The mouse is not measured; the gamepad is never blocked by ReShade.
- **Copy summary** puts the summary lines on the clipboard. "Send logs" copies the newest 3 self-test reports.
- **Check by hand once** (6 steps):
  1. ReShade > Home: turn on **DisplayDepth.fx**. The left half must show the scene in grey levels (near dark, far
     light), not all black, not all white, not upside down. If it is flat: Add-ons > Generic Depth > tick "Copy depth
     buffer before clear operations" and look again.
  2. Global preprocessor definitions: RESHADE_DEPTH_INPUT_IS_REVERSED=0, ..._IS_UPSIDE_DOWN=0, ..._IS_LOGARITHMIC=0;
     RESHADE_DEPTH_LINEARIZATION_FAR_PLANE as the self-test prints it (about 20000).
  3. Add-ons > Generic Depth: the selected buffer is 1920x1080 (the screen size) with many draw calls.
  4. Press Print Screen: a picture appears next to the game exe (SavePath=.\) and is not black.
  5. With the ReShade window open, press W: Rorschach must not walk. The gamepad is not blocked; tick "Freeze while menu
     open" if you use one.
  6. Turn DisplayDepth.fx off again.

**Engine log (experimental)** (its own section; session only, never saved)
- The retail game was built with its debug log compiled out: the real log function has two callers in the whole exe,
  which is why `logdump.txt` stays empty and why `logchannels`, `ignorelogchannels`, `showdefaultlogs`, `ignorealllogs`
  and `logdumpfile` in `local_config.txt` change nothing (read from code). The messages are still in the exe, each as a
  call to an empty function with its text pushed just before. **Capture engine messages** re-points 203 of those calls
  ([archive], [LoadBlock], [Memory], [PhysX], [Script Runtime], ... 44 channels) to the add-on, which formats them safely
  (an unreadable text pointer prints as "(bad ptr ...)") into a viewer: channel list with counts, text filter, Pause,
  Clear, **Save to probes folder** (`watchmen_menu_reports\probes\engine_log_<date>_<time>.log`, copied by Send logs).
  **Also math warnings** does the same for 855 "Invalid Sqrt argument" / "Division by zero" checks. **Also write engine
  messages to watchmen_menu.log** (at most 200 lines a minute, prefix ENGINE). At most 20 lines a second per message;
  identical lines within a second fold into one ("(x12)"); messages from loading threads show their thread id.
- Once a message's 20 lines of the second are used, further calls cost no system call and no lock (only a few
  counters). A call site that fires 2000 times or more within one second is put back to the game's empty function by
  the add-on itself on the next frame (logged: "Engine log: site 0x... was called N times in one second; restored (too
  frequent to capture)."; counted on the panel as "too frequent (restored) N"); untick and tick its box to try it again.
- Each call site is checked byte for byte first (the call, the push of its text, the empty function's 16 bytes), changed
  with one atomic 4-byte write, and put back when you untick, on Switch everything off and when the add-on unloads; a
  site left by an earlier load is put back at start-up. The add-on's code keeps every register, the flags and the FPU /
  SSE state of the game's code. **Experimental: it changes about a thousand call instructions in the game's code while
  it runs.** Switch it off if anything misbehaves.

**Controls viewer** (Profile section, under "Show SETTINGS.kpw")
- **Show controls (from SETTINGS.kpw)**: the button map the game saved (it saves it when you leave its Options menu), per
  device (KEYBOARD_MOUSE first) and player: action -> keys / buttons, e.g. "Attack 0 (fast)" = "Delete, Mouse Left";
  debug actions greyed; the two controller product names and the keyboard-only flag. Read only: change controls in the
  game. Mouse buttons are stored as 256 + the button (inferred from the fit: every code in the files examined then has a name).

**Probes (read-only, for the next test session)** (its own section, all off, never saved)
- Each box starts one probe. It only reads the game's memory (P2 also asks the game for the head-bone position, a pure
  query) and writes one text file `Data\Engine\watchmen_menu_reports\probes\<name>_<date>_<time>.log`; it stops by itself
  and the box unticks. The log says "Probe <name>: started (...)" and "Probe <name>: finished, N lines, file ...".
  **Send logs** copies every probe file of the session into the report's `probes` folder and lists them in `REPORT.txt`.
- **P1 cam_frame** (300 frames, before and after each game update): every camera the game holds and which one is drawn,
  the hero's camera data and active camera, the camera effects, the fight-camera settings (for the pad distance), the
  player's lock list and movement direction, the mouse, and the thread of each phase. Run it while walking, in a fight
  with a pad, in a cutscene and during a finisher (one run each: tick it again).
- **P2 cam_fp_head** (120 frames): the head, neck and pivot bone positions the game answers for both heroes, their
  height above the feet, and whether a separate head model exists (for first person).
- **P3 cam_photo_check** (one line per second while photo mode is on, 60 lines): the HUD / subtitle requester lists with
  the add-on's key, the HUD, tutorial, subtitle and boss-HUD nodes' switches, the player lock list, the hidden
  characters, the mouse lock. Note in your test notes whether the hidden characters' shadows stay.
- **P4 cam_move_basis** (every frame while first person is on, 600 lines): your view direction, the game camera's
  direction, the direction the game uses for the stick, the hero's facing / move direction, the stick and WASD. It
  decides whether "Movement follows the view" works.
- **P5 cam_cut_events** (on every change, until you untick it): the finisher camera's state, its slow-motion value, the
  game's time multiplier and physics rate, the shake flags. It tells us whether finisher slow motion can be removed
  while keeping the shots.
- Overlays group (each stops by itself or when unticked; files `ov_<name>_<date>_<time>.log`):
  - **ov_camera** (10 samples, one every 6 frames, in a level): the render object's camera, viewport count / index, the
    three matrices and the field of view / aspect / near / far derived from them, the view x projection check, the
    camera node's own matrix and settings, the game's and ImGui's screen sizes, both heroes projected. It settles that
    the matrices the overlays use are this frame's main camera and that the screen mapping is right.
  - **ov_callbacks** (once a second until unticked, 120 s at most): how often the "OSD" overlay, the overlay event and
    this window drew, with the menu open and closed. Tick it, close the menu for 10 s, open it, untick.
  - **ov_npc** (one snapshot, up to 48 characters): type, health, mood, the AI root behaviour (type name and raw
    fields), the AI state, the current behaviour, and the whole animation chain (page block, animation state, blend
    sources, animation slots): it decides where the animation's clip name lives.
  - **ov_engine_stats** (3 frames): the statistics counters and the game's statistics console object.
  - **ov_damage** (60 s): every damage event the hook sees: who hit whom, health before / after, attack id, knockout, and
    where its number was placed.
  - **ov_log_sites** (one pass, nothing changed): checks every engine-log call site's bytes on the installed exe.
- Physics group (files `phys_<name>_<date>_<time>.log`; PhysX is only read, right after the game's update):
  - **phys_layer** (10 samples, in a level; aim at a trash can, then at a body): the installed PhysXCore.dll (path, version,
    SHA-256, each of the 24 function slots the add-on uses: "ok" or "DIFF"), whether the physics scene is idle after the
    game's update and while ReShade presents, your hero's capsule (class, mass, flags, collision group and masks, its
    position against the character's), the 32 x 32 collision-group table, the camera's forward direction, and what the
    crosshair hits (wall distance; the first body or prop: group, class, mass, owner). It settles the PhysX build, the
    write moment, the prop group and the camera direction the gun uses.
  - **phys_corpses** (one line per second, 10 min at most; play a big fight with and without "Keep dead bodies as
    ragdolls"): every dead body (seconds since death, placeholder, in the game's lists, its capsule height and fall speed,
    bodies awake), the PhysX step time, the frame time and the process memory.
  - **phys_capsule** (120 frames; walk, jump and fall): your capsule's position, speed and flags against the character's
    position and the stored ground normal (for the noclip wall check and fly tuning).
  - **phys_collision** (one snapshot; stand next to a dead body): the collision masks of your capsule and of dead bodies
    and the group pairs; it says whether real contact needs one switch or a mask change.
- AI and heroes group (files `ai_<name>_<date>_<time>.log`; the first line names the add-on version, the probe, the
  time, the game frame and the level; nothing is sent to the game):
  - **ai_npc** (twice a second for 20 s; run it with practice or dance on): every active character's health, minimum
    health, AI state, behaviour handler and active behaviour (with their script classes), forced state, the first
    behaviour entities and their raw flag bytes, the animation controller's speed fields and the animation state. It
    settles how the game marks a paused behaviour and which state the dance ids pick.
  - **ai_anim_tree** (button, one snapshot): the animation class tree of the nearest enemy and of your hero with every
    state's name, file id and state id: the next build can then offer fidgets and gestures by name.
  - **ai_swap** (twice a second for 10 s, 10 s more after each swap step): the player controls, both heroes' bindings and
    behaviours, the game mode and the camera being drawn.
  - **ai_hits** (60 s): every hit with the victim's animation state at the hit, the attacker's last special move, and the
    game's log / achievement objects: it settles how to count counter attacks. The hits come from the session-stats hook
    (DecreaseHealth exit, it only reads); the probe installs it when 'Count session stats' never did, and its header says
    whether it is in place.
  - **ai_scene** (4 times a second while you are locked, 60 s): the camera scenes that hold you, their skip flags and
    raw fields, and when you are unlocked; press the game's skip button during a scene.
  - **ai_speed** (every frame for 5 s; run straight with hero speed on): your position, real speed, the animation speed
    fields and state.
  - **ai_weapons** (button, one snapshot; after taking or dropping a weapon): every character's weapon and its fields.
- Sound and ReShade group (files `audio_<date>_<time>.log` and `depth_timeline_<date>_<time>.log`; read only):
  - **Write audio probe** (button; 3 samples: now, 2 frames later, 60 frames later; press it in a level with music
    playing, then tick Music off and press it again): SoundCtrl's four factors and raw members, every sound group (name,
    volume, its low-level target / current volume, its parent group), the Options volumes and the game's "save the
    settings" flag. It settles whether the **enemy voices** group belongs to Voice or Effects (which box silences enemy
    shouts), that the factor reaches the groups, and that the save flag stays 0.
  - **Record depth events for 2 frames** (box; unticks itself): every depth-buffer bind, clear and draw burst of two
    frames, in order, and the depth-buffer table. It settles whether the game clears or redraws its 1920x1080 depth
    buffer after the 3D scene (the HUD), which decides Generic Depth's "Copy depth buffer before clear operations" /
    clear index advice and explains a flat depth sample.

**Hotkeys** (section Hotkeys; only while the game window is active and the menu is closed)

| Keys | Action |
|---|---|
| Ctrl+F2 | Invulnerable heroes on/off |
| Ctrl+F3 | Infinite rage / charge on/off |
| Ctrl+F5 | Game speed on/off (the slider value) |
| Ctrl+F6 | Freeze the game on/off |
| Ctrl+F7 | Enemy mood: default > never attack > aggressive |
| Ctrl+F8 | Teleport: save slot 1 |
| Ctrl+F9 | Teleport: go to slot 1 |
| Ctrl+F11 twice within 3 s | Restart at last checkpoint (during a cutscene: refused, then once more within 3 s loads anyway) |
| Ctrl+P | Photo mode on/off (only with "Allow photo mode" ticked) |
| not bound | slots 2-4 save / go, speed 0.25 / 0.5 / 1 / 2, one-hit kills, restart level (twice), status line, send logs; enemies never attack on/off, enemy knockback on/off (x1 <-> the last value, x5 the first time), ragdoll on every hit on/off, void rescue automatic / off; camera: first person on/off, gameplay camera field of view on/off, no finisher camera shots on/off, no camera shake on/off; hide / show the world overlays; physics: bring enemies to me, bring dead bodies, stack dead bodies, physics gun grab / drop, physics gun throw, noclip / fly on/off; AI and heroes: practice mode on/off, clear the room (twice within 2 s), swap heroes, hero speed on/off; sound: music off / on, game sound off / on (music, effects, voice) |

- **Change** a key in the menu: press it with Ctrl and / or Shift (Esc cancels). Refused: the game's own keys
  (Esc, Enter, F1, Home, Space, Q, E, F, W, A, S, D, arrows, Delete, End, PageDown; the game ignores Ctrl / Shift, so
  Ctrl+Q would still be "Q" for it), Home / PrintScreen (ReShade), F4 / F10 / F12, Alt, and keys without Ctrl or
  Shift. A key used by another action offers a swap. If you changed the game's own keys, avoid those here too.
- A key used twice in the settings file: one of the two is unbound when the file is read. A key your file sets wins over a
  default the file does not mention (a slot new in this version, for example `photo=Ctrl+P`); otherwise the later slot is
  unbound. Each one is logged ("Hotkeys: photo=Ctrl+P dropped: already used by status ...") and shown in yellow in the
  Hotkeys section until you change a key.
- Every hotkey writes a log line ("Hotkey Ctrl+F2: Invulnerable heroes ON.").

**Settings file**: `Data\Engine\watchmen_menu.ini`
- Remembers every box, slider and choice (except "Unlock all abilities"), the hotkeys and the teleport slots. Buttons
  (load, teleport, skin check ...) are never saved. Saved when the menu closes, 2 s after a hotkey toggle and after a
  teleport slot is saved. (ReShade does not unload the menu when this game exits, so there is no save "when the game ends".)
  The file is written by a short background thread, so the game does not wait for the disk; the line
  "Settings: ... written (menu closed)." and the panel's "saved at" appear one frame later. A save asked for while the
  previous one is still being written follows right after it, with the newest values.
- If the folder path is too long (the file name `watchmen_menu.ini.tmp` must fit in 259 characters), there is no
  settings file: the Settings file line says "settings file disabled: the install path is too long (N characters;
  Windows allows 259)" and ReShade.log has the same warning.
- Applied once, on the **first frame in a level** (not in the main menu), so each hook installs exactly as when you
  tick the box by hand. A box you changed before that keeps your choice.
- **Crash guard:** after the options change (by you, or when they are restored) the file marks them as untested;
  once a level has run normally for 60 s with them it marks them as fine. If the game ends before that (a crash, or
  quitting within 60 s), they are not applied at the next start. Getting back to the main menu after they ran in a
  level (any time) also marks them as fine, because this game never tells the add-on that it is closing; so a quit from
  the main menu is never taken for a crash; a yellow line offers **Apply saved settings** and
  **Discard saved settings**. Anything you change in that session is still saved; the other saved options are kept
  until you apply or discard them. The same holds with "Restore these settings when the game starts" off.
- Bordello changes apply when a level loads, so a restored Bordello box acts from the next load; its Dominatrix_3 part
  only after the game has been at the main menu. Box **Apply the Bordello box already at the main menu (bordello_early)**:
  the first level then loads restored, Dominatrix_3 included.
- **Reset settings file to defaults** (asks first): everything off, hotkeys back to the defaults, slots cleared.
- Edit the file only while the game is closed. A file with an unknown format is renamed `watchmen_menu.ini.bad`.
- Section `[profile]`: `profile_dir=` (empty = find the profile folder automatically), `backup_on_start=1`
  (automatic backup when the game starts), `editor_file_mode=0` (the save editor's file mode at the title screen),
  `backup_copy=1` and `backup_copy_dir=` (copy every backup to a second folder; empty = `%LOCALAPPDATA%\WatchmenMenu\backups`).
- Sections `[combat]`, `[physics]` and `[speed]`: `[combat] mood=0..3` (0 default, 1 never attack, 2 aggressive, 3 ignore
  you (idle); a file written by a build whose mood 1 was "passive" is read as never attack), `onehit_in_pairs=0`; `[physics] knockback=1.00` (1..20),
  `knock_ragdoll=0`, `knock_bosses=0`, `void_rescue=1` (0 off, 1 automatic, 2 on by itself), `void_mode=0` (1 = let the
  game restart), `launch_recorder=1`; `[speed] pair_normal=1`. Out-of-range values are clamped.
- **Switch everything off** (Log section) also sets enemy mood to default, knockback x1, ragdoll on every hit and Also
  bosses off, "Also during counters, throws and grabs" off, and the void rescue back to Automatic (it then does nothing,
  because every protection is off). The launch recorder (log only) and "Normal speed during counters" (acts only above
  1x) stay as they are.
- Section `[camera]`: `fov_on=0`, `fov_mul=1.00` (0.6..1.6), `fov_cuts=0`, `shake_off=0`, `recoil_off=0`,
  `roll_off=0`, `dist_on=0`, `dist_mul=1.00` (0.5..2), `cuts_off=0`, `photo_allow=0`, `photo_hide_hud=1`,
  `photo_hide_subs=1`, `photo_hide_player=0`, `photo_hide_partner=0`, `photo_freeze=1`, `photo_speed=3.00` (m/s,
  0.2..20), `photo_mouse=2.50` (milliradians per pixel, 0.5..10), `photo_stick=2.00` (rad/s), `photo_invert_y=0`,
  `fp_allow=0`, `fp_mode=0` (1 = look freely, 2 = follow the game camera), `fp_steer=0`, `fp_fov=60.00`, `fp_up=0.06`, `fp_fwd=0.10`, `fp_near=0.20`,
  `fp_hide_head=1`, `fp_smooth=0.00`, `fp_mouse=2.50`, `fp_stick=2.00`, `fp_yaw_limit=75.00`; `[hotkeys] photo=Ctrl+P`,
  `fp=`, `fov=`, `cuts=`, `shake=`. Photo mode / first person themselves (on or off) and the probes are never saved.
- **Switch everything off** (camera) also stops photo mode and first person (their undo runs right after the next
  game update), unticks every camera box including the two "Allow" boxes, puts the game's values back (finisher flag,
  low-health roll, camera distances) and stops every probe.
- Section `[overlays]`: `health=0`, `health_heroes=1`, `health_self=0`, `health_numbers=0`, `damage=0`,
  `damage_heroes=1`, `damage_others=0`, `npc=0`, `npc_radius=15.00` (3..60), `npc_max=12` (1..32), `npc_detail=0` (1 =
  full), `npc_heroes=0`, `show_disabled=0`, `engine_stats=0`, `draw_closed=0` (experimental); `[hotkeys] overlays=`. The
  statistics overlay page, the engine log and the probes are never saved.
- **Switch everything off** (overlays) also unticks every overlay box (the sub-boxes go back to their defaults),
  sets the statistics console page back to 0, puts every engine-log call site back, unregisters the closed-menu drawing
  and stops the overlay probes.
- More `[physics]` keys: `bring_max=12` (1..24), `bring_fighting_only=1`,
  `persist_ragdolls=0`, `keep_corpses=0` (both experimental: a saved 1 patches on the first in-level frame, after the
  byte check), `corpse_kick=0`, `kick_strength=1.00` (0.5..3), `gun_throw=20.00` (5..40), `gun_living=0`,
  `fly_speed=8.00` (2..30), `fly_mode=0` (1 = fly, walls stop), `fly_up=82`, `fly_down=67` (Windows key codes); `[hotkeys]
  bring_enemies=`, `bring_bodies=`, `stack_bodies=`, `gun_grab=`, `gun_throw=`, `fly=`. "Allow moving dead bodies", the
  physics gun box, "Allow noclip / fly", noclip itself and the unknown-PhysX box are never saved.
- Section `[ai]`: `hero_speed_on=0`, `hero_speed=1.00` (0.5..1.5), `hero_speed_partner=0`,
  `skip_tours=0` (experimental), `stats_extra=0` (experimental: the three counting hooks install with "Count session
  stats"), `dance_radius=15.00` (3..40), `clear_radius=30.00` (5..100); `[hotkeys] practice=`, `clear_room=`,
  `swap_heroes=`, `hero_speed=`. Practice mode, dancing, the Allow boxes (dance, clear room, swap, weapons), "My weapon
  never breaks" and the probes are never saved.
- Section `[sound]`: `music_off=0`, `effects_off=0`, `voice_off=0`, `music_level=1.00`,
  `effects_level=1.00`, `voice_level=1.00` (0..1; out-of-range values are clamped); `[hotkeys] music=`, `all_sound=`. The
  ReShade self-test boxes (depth sample, GPU timing, test screenshot) and the two probes are never saved.
- **Switch everything off** (sound / ReShade test) unticks the three sound boxes and puts the levels back to 1
  (the game's factor goes back to 1.0 right after the next game update wherever it is not 1), stops a running self-test,
  input test and the two probes, and unticks the three experimental self-test boxes.
- **Switch everything off** (AI and heroes) unticks practice (the enemies' AI goes back on right after the next
  game update, their minimum health back), stops the dance, puts your hero's speed and the camera scenes' flags back,
  unticks every Allow box and the counting box, swaps back if you are playing your partner, and stops the ai probes.
- **Switch everything off** (physics) puts the StateDead and area code back at once, unticks every physics box,
  turns noclip off (its flags go back right after the next game update), drops what the gun holds and stops the physics
  probes.

