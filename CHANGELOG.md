# Changelog

All notable changes to EXVS Launcher. The release workflow (.github/workflows/build-release.yml) uses the
section of the released version as the release notes.

## [Unreleased]

## [1.12.1] - 2026-12-15
- **Replays are downloaded only from a valid HTTPS certificate.** The LM replay sync (and its file list) no longer
  accepts any certificate over https, so nobody between the PC and the server can swap the replay files the game
  reads. A group server with a self-signed certificate is reached with http:// instead.
- **Includes EXVS Overlay 1.7.0**: menu in English, Spanish, Chinese and Japanese (it follows the launcher's language),
  Netcode tab, optional fresher input, minimum delay, and **Watch** no longer stops about 10 seconds into the battle
  (see the overlay's release notes).

## [1.12.0] - 2026-12-13
- **One serial per PC.** A game folder copied from a friend keeps the friend's serial, and two PCs with the same
  serial break each other's online matches (they never connect, or one cancels the other's search). Before the game
  starts, the launcher asks the card server whether another PC already uses this serial; if so, the server gives
  this PC a new free one, the launcher saves it (Settings > Account > Serial) and a message shows the new serial.
  Only a hash of the PC's Windows id is sent, never the id. No answer from the server = the game starts as always.
  Not checked in Solo, with a local card server or with the online mode (Class Match G) on.
- **Includes EXVS Overlay 1.6.0**: low latency present, shorter menu with (?) help, and the optional late frame
  start, short wait rescue, catch-up, sub-frame sync and desync finder (see the overlay's release notes).

## [1.11.0] - 2026-12-09
- **Global replay sync no longer brings replays that close the Live Monitor.** A match recorded with fewer than 4
  players can keep garbage data in its empty player slots; when a team points at such a slot, LATEST REPLAYS (GLOBAL)
  closed the LM as soon as it scrolled to it. The sync now leaves those replays out of the list (and deletes their
  files), whatever card server sends them. The log names each one it leaves out.
- **Clean bad replays** (Settings > Gameplay > Replays): takes those replays out of every replay list already on
  the PC (GLOBAL, STORE, tournament). The old list is kept as `replay_list.json.bak_badreplays`; GLOBAL's files are
  deleted, a player's own STORE replays are kept on disk.
- The same check runs **by itself every time Play starts the Live Monitor** (after the Global sync), so a bad
  replay never stays on the list; the button is for doing it by hand.
- **Live** list fixes: an ended live no longer fails to show ("cannot use value() with null"); a live that never got
  to the battle is marked **Didn't start** instead of offering **Watch**, shows no empty unit boxes and isn't
  counted in the live pill.
- Still bundles **EXVS Overlay 1.4.0** (unchanged).

## [1.10.0] - 2026-12-09
- **LiteMonitor comes with the launcher** (LiteMonitor 2.1.0, LazySheep's light Live Monitor, Furshow's fork): the
  launcher writes `LiteMonitor.exe` in the game folder when it isn't there, and when a new launcher brings a new
  LiteMonitor it replaces the one it installed (a running one is kept as `LiteMonitor.old.exe` until it closes). A
  LiteMonitor.exe the launcher didn't install is never replaced on its own: the Play page offers **Update**.
- Still bundles **EXVS Overlay 1.4.0** (unchanged).

## [1.9.0] - 2026-12-09
- Bundles **EXVS Overlay 1.4.0**: Live spectating, 1 on 1 lives, online delay down to 2 / agreed delay / IPv6 between
  overlays, vsync off option.
- **Live** page (experimental, public testing):
  - **Watch** now plays the battle in this PC's Live Monitor through the EXVS Overlay: no LiteMonitor, no second Live
    Monitor. If the Live Monitor is closed, Watch starts it (the battle shows in ~8 s; 1-3 s when it is already open).
    The watching box says what it is doing (getting the battle, awakening selection, battle frame...). Needs the
    overlay 1.4.0 in the game folder.
  - Battles show **who plays**, and once a battle ended its **units, stage and result**, in the card server's Battle
    History layout (unit picture, player, unit name; green won, red lost, grey draw).
  - Battles that just ended stay in the list (replay from the start), also online ones.
- **Router port (UPnP)** (Online > Online, off by default): while the client runs, the router forwards the game's
  online UDP port (48001 + cabinet - 1) to this PC, and the mapping goes away when the client closes (2 h lease,
  renewed every 30 min). Own UPnP client (SSDP + SOAP on the game's adapter); says when the router's own address is
  a provider-shared one (CGNAT), where an open port may still not be enough.
- **Change cabinet and restart**: changing the cabinet number (Online > Online port, Settings > Account) while the
  game runs asks to close the client, writes the number and starts it again; the Live Monitor keeps running.
  "Undo the last change" puts the previous `29\testmode_pcb.json` back the same way.
- **Servers** (Live page): every saved card server at once: answers or not, round trip, the battles being played
  there now and who plays them; Use switches this PC to that server.

## [1.8.2] - 2026-12-08
- **Online** page: the "Your LiteMonitor is too old for online mode" warning showed up even with LiteMonitor 2.x in
  the game folder when the Live Monitor program picked in Settings was another copy. The launcher now checks every
  LiteMonitor it knows (game folder, the selected program and the ones in its list), and turning online mode on
  selects the one that supports it.

## [1.8.1] - 2026-12-07
- Bundles **EXVS Overlay 1.3.3**: optional fixed online delay (About tab, `net_delay_fixed=N`), the delay from ping
  can now go up to 12 frames (was 9) for long-distance matches, and frame pacer / time sync from 1.3.2.

## [1.8.0] - 2026-12-07
- Bundles **EXVS Overlay 1.3.1** (adaptive online input delay, delay from ping).
- **1on1 and CPU matches** (Settings > Gameplay > Replays, off by default): with Replays on every machine, also keeps
  the replay of matches with fewer than 4 human players, such as the 1on1 festival rules or a match with a CPU
  partner (the game only records 4-human matches). Writes M1kou's patch `RecordCpuMatch` on save and before Play.
- **Card profiles** (Settings > Account > Player card): keep several cards (card name + access code) and pick the one
  Play logs in with; Add, rename (Profile name) and Delete. The card in use stays in SnowLauncher.ini and card.ini as
  before; the list is in EXVSLauncher.ini [Cards]. The card you had becomes the first profile.
- **Saved card servers** (Settings > Account > Server): keep several card server addresses with a name and pick the
  one Play connects to; list in EXVSLauncher.ini [Servers], the current server becomes the first entry.
- Play page: the Card and Server boxes get a switch button (⇄) to go to the next card / server when there are several.

## [1.7.1] - 2026-12-04
- Bundles **EXVS Overlay 1.2.9**: the game no longer closes a couple of minutes after an online match on some PCs
  (an empty results list read without a check, access violation at `vsac29_Release.exe+0x7C4F10`).

## [1.7.0] - 2026-12-03
- Bundles **EXVS Overlay 1.2.8** (Sound tab, Live Monitor downloads, replays to the card server). Game volume needs it.
- **Global replay sync** (Settings > Gameplay > Replays): when Play starts the game's Live Monitor, the launcher first
  gets the card server's online replays for REPLAY > GLOBAL all at once (`29\replay_global` and its `replay_list.json`)
  and tells the Live Monitor which one it has last (`29\download\data.json`), instead of the Live Monitor downloading
  them itself one every ~5 minutes. Also a Sync now button (with the Live Monitor closed). On by default; needs a card
  server with the LM replays update (Server-Infinite ClassRate), other servers are left alone.
- **LATEST REPLAYS (STORE) shows only the store's replays again**: M1kou's replay patch (Replays on every machine)
  added every unlisted `.bin` of every `29\replay_*` folder to the store list when the Live Monitor started, so the
  GLOBAL and tournament replays appeared there too. Its `AutoRegisterReplayBins` is now off by default and a setting:
  **Loose replays** (Settings > Gameplay > Replays), written to the patch's config on save and before Play starts the
  Live Monitor.
- **Game volume** (Settings > Gameplay > Sound): a 0-100 slider and Mute for the game's music, voices and effects.
  Saved in `EXVSOverlay.ini` (`volume`, `mute`), the same setting as the EXVS Overlay's Sound tab, and applied by the
  overlay when the game starts (needs EXVS Overlay 1.2.8 or newer). Keyboard / controller: left and right move it by 5.
- **Cabinet number** (Settings > Account): pick which cabinet (PCB) of the store this PC is, 1 to 16, without
  opening the test menu (`29\testmode_pcb.json` networkId). Every PC on the same Live Monitor needs its own number.
  Saved right away, only with the game closed; in online mode it is the same setting as the UDP port.
- **Online mode** (Online > Online): one button turns the game's online mode on or off (Class Match G, Mix
  Match...), instead of the ClassMatchG .bat files. It also picks the internet adapter and Client + LM, and puts your
  VPN adapter and play mode back when it is turned off. The tab shows the serial the card server's admin needs and
  lets you change the game's UDP port. Only with the game and the Live Monitor closed; backups in
  `ClassMatchG\backup`. Needs LiteMonitor 2.0.0 or newer on the PC that runs the Live Monitor. Solo asks to
  turn it off first.
- **Splitscreen in online mode** (experimental): with the online mode on, every copy starts online too, on the internet
  adapter of the Online page, each with its own serial and UDP port. Copies follow the mode of the game folder, so
  turning it off puts them back to In-Store.
- **Splitscreen serials**: each player's serial is shown on their card, with a copy button; players 2 to 4 can change
  theirs, and the session doesn't start if two are equal. Player 1 always has this PC's serial (it used to keep an old
  copy of it).
- **Solo mode (hidden)**: 7 quick clicks on the launcher logo show a **Solo** play mode. It starts the client and
  LiteMonitor in the background on this PC only, both on 127.0.0.1, so the game runs without a VPN, a network
  adapter or another PC (for example offline). Needs LiteMonitor.exe in the game folder (or picked as the Live
  Monitor program). 7 more clicks hide it again.
  The game loader (bngrw.dll) never looked at the last network adapter Windows lists, which is the loopback one, so
  it answered "Failed to find interface". The first Solo play patches that loop (2 instructions, backup
  bngrw.dll.before_solo); other modes behave as before.

## [1.6.1] - 2026-11-23
- Bundles **EXVS Overlay 1.2.6** (Custom Training plays NPCs in every slot). Custom Training needs it.
### Custom Training
- **NPCs for you or the first 3 CPUs** came out as the training's default RX-78s (only CPUs 5-10 got their NPC).
  Fixed by EXVS Overlay 1.2.6, now the minimum version for Custom Training.

## [1.6.0] - 2026-11-23
- Bundles **EXVS Overlay 1.2.5** (Custom Training works with clone units). Custom Training needs it.
### Custom Training
- **NPCs**: the game's 150 CPU units (the grunts of the CPU battles: Byarlant, Char's Z'Gok, GINN, Jegan, Geara
  Zulu...) are in the unit list, in their own **NPCs** tab, with a picture made from their VS art. No mod is needed
  (like the bosses). The ones whose moveset lacks some player movements show "may not work" (!) when you play them.
  Enabled NPC mods of the Mod Manager are not listed twice.
- **Clone units** of the Mod Manager's enabled clone mods are in the unit list (their own "Mods" tab, and in the
  cost tabs), with the base unit's picture and the clone's cost. Needs EXVS Overlay 1.2.5 to start with clones on.
- Fixed costs in the unit list: Char's Zaku II 1500, ZZ Gundam 3000, Qubeley 3000, Full Armor ZZ Gundam 2500 and
  Gundam 00 Diver Ace 2000 (they now match the game's cost table).

## [1.5.0] - 2026-11-22
- Bundles **EXVS Overlay 1.2.4** (unchanged).
### Steam
- **Add to Steam** (Settings > Launcher > Steam): adds the launcher to the Steam library as a non-Steam game, named
  "Gundam Extreme VS 2 Infinite Boost", for every Steam account on the PC (an existing entry is updated, never
  duplicated; the old `shortcuts.vdf` is kept as `shortcuts.vdf.bak`). If Steam is open, it closes and opens again, since Steam only reads its shortcuts at start.
- **Open through Steam**: starts the launcher again from Steam. Opened from Steam, Steam Input reaches the launcher
  and the game: the Steam Link on-screen controller, a Steam Deck or any pad Steam supports works as an Xbox
  controller, also in Split screen. Same shortcut format as Supermedo's Bloodborne PC launcher.
### Fixes
- **Play** brings the game window to the front once it opens. Started from Steam (Big Picture, Steam Link) it
  used to open behind the launcher or Steam.

## [1.4.1] - 2026-11-22
- Bundles **EXVS Overlay 1.2.4** (unchanged).
### Fixes
- **Settings toggles**: turning a toggle off (Quick skin change, Frame rate limit and the others) works on the first
  click again. It stayed ON on screen and wasn't saved until another setting changed.

## [1.4.0] - 2026-11-22
- Bundles **EXVS Overlay 1.2.4** (loads the replay patch).
### Replays
- **Replays on every machine** (Settings > Gameplay > Replays): the game keeps a match replay only on the machine it
  sends to the Live Monitor; with this on, every machine keeps its own copy in the game's replay list (and the Live
  Monitor adds loose replays to its list). Like the game, only matches with 4 human players are recorded. It uses
  **M1kou**'s "EXVS multi-function patch" (20261028), shipped unmodified with the author's permission: turning it on
  writes `Replay\` in the game folder (`EXVSReplay.dll` and its settings, with its input blocking and time rental
  free play bypass off), and EXVS Overlay 1.2.4 loads it. Thanks to M1kou.
### Credits
- Special thanks: SnowLauncher by Snow, aerial, M1kou, the ESVS2IB 4P launcher and the EXVS community.

## [1.3.3] - 2026-11-22
- Bundles **EXVS Overlay 1.2.3** (team cost per team in Custom Training).
### Custom Training
- **Team cost per team**: each team on the **Custom** page has a cost box (numbers only, 1500 to 99000; 6000 is the
  game's), for matches like 1v2 with more cost for you. Needs **Team cost** on and EXVS Overlay 1.2.3.

## [1.3.2] - 2026-11-22
- Bundles **EXVS Overlay 1.2.2** (Custom Training matches of 5 to 10 units).
### Custom Training
- **Up to 10 units**: six more CPUs, so 1v4, 3v3, 5v5, 1v9, 9v1 and everything between. **＋ Add CPU** shows while
  the match has fewer than 10 units; your team takes up to 9 (you and 8 CPUs) and the enemy team always keeps one.
  Needs EXVS Overlay 1.2.2 (it adds the extra units inside the game). The result screen shows 4 of the units.

## [1.3.1] - 2026-11-21
- Bundles **EXVS Overlay 1.2.1** (Custom Training layouts up to 4 units, result screen and rematch in every layout).
### Custom Training
- **Teams of your choice, up to 4 units**: 1v1, 1v2, 2v1, 1v3, 2v2 or 3v1. Each team has a **＋ Add CPU** button
  (while there's room), every CPU card a **✕** to take it out of the match, and any CPU card can be **dragged to
  the other team**. The enemy team always keeps at least one CPU. The mode shows between the teams.
- Team cost, the result screen and the rematch work in every layout. Needs EXVS Overlay 1.2.1.

## [1.3.0] - 2026-11-21
- Bundles **EXVS Overlay 1.2.0** (it runs Custom Training inside the game).
### Play button
- The Play button turns into **Close** only when what the selected mode starts is running: with the Client open,
  choosing **Live Monitor** shows Play again (to start only the Live Monitor). Close closes only that part
  (Client, Live Monitor, or both for Client + LM); Settings › Force close still closes everything.
### Card server chip
- The Play page chip now shows the card server of your settings, local or remote: **Card server online / offline**
  (or Local server on / off). The launcher checks it every 10 seconds (any HTTP answer = online). When it's
  online, clicking the chip opens its page in the browser (the Server-Infinite web panel for a local server).
### Custom Training
- New **Custom Training** page (**Custom** in the menu): VS Training as a 2v2. Pick your unit (or the one picked
  in game), a partner and two enemies from a picker with pictures, cost tabs and search (249 units, 13 bosses,
  Eldora Dotress), or **Random** for a new unit every match, or random by category: **Random 3000 / 2500 / 2000 /
  1500** and **Random boss**. CPU behavior (stand still, easy … extreme, walk, evade, jumps) and EX type per slot
  (or **Random**: a new F / S / E every match), random stage, and team cost (COST OVER ends the match).
  Changes apply to the next VS Training match, with the game open; turning it off brings the normal 1v1 back.
- The partner card has **Ally / Off / Enemy**: Off = **1v2** (you against the two enemies), Enemy = **1v3** (the
  card moves to the enemy team as Enemy 3). The card can also be dragged to the other team. Random stage works in all
  three; team cost works in 2v2 and (experimental) in 1v3 and 1v2.
- It runs on the bridge of aerial's free, non-commercial "2v2 Training Extension" 1.1 (QQ group 1132405231),
  embedded unmodified and written to `Training\` with its license the first time it's turned on, after accepting
  the license. The EXVS Overlay 1.2.0 or newer loads it inside the game; it accepts any 1.13.30 client (build
  check instead of exact exe hashes). Not an official aerial release: see `Training\README.txt`.

## [1.2.1] - 2026-11-19
### Fixed
- Splitscreen: with two DirectInput controllers of the same model (e.g. two DualSense), every copy read both.
  The launcher now lists each DirectInput controller on its own (numbered when several have the same name, and
  lit up when pressed) and gives each copy only its player's device (`Path` in its `config.ini` instead of the
  controller name). Players saved with a DirectInput controller in 1.2.0 keep it while only one connected
  controller has that name; otherwise the page asks to choose which one.
- Splitscreen: a copy could refuse to start with "Only one of InterfaceName and IpAddress can be specified in
  config.ini" (after playing normally first). The player's `config.ini` kept the game folder's `InterfaceName` when
  it appeared twice or the file started with a UTF-8 BOM; every `InterfaceName` / `IpAddress` line is now removed
  before the player's address is written.
- A fixed IP address for the Client or Live Monitor no longer leaves `InterfaceName` next to it in the config file.
### Changed
- Splitscreen: the Live Monitor the session started closes when the splitscreen ends (all copies closed or
  **Stop**). A Live Monitor that was already running before the session is left open.

## [1.2.0] - 2026-11-19
### Splitscreen
- New **Split** page: 2, 3 or 4 players on one PC. Each player gets a copy of the game and picks the **screen** it
  opens on. Players on the same screen share it (side by side for 2, 2×2 for 3-4); a player alone on a screen gets
  the whole screen. A black backdrop covers each screen in use, and the layout preview shows every screen.
- Each player picks a controller (Xbox / XInput 1-4, a DirectInput pad or the keyboard) and their own card. The
  player whose controller is pressed lights up on the page and in the layout preview.
- Every copy is a cabinet of its own: the launcher writes `Splitscreen\P1`…`P4` with its own `config.ini`,
  `card.ini`, serial and cabinet number (`29\testmode_pcb.json` networkId 0-3), and starts the game as
  `vsac29_Release.exe "<player folder>"`.
- Each copy needs its own address on the network: free addresses next to the chosen adapter's are added for
  the session only (one Windows permission prompt) and removed when the last copy closes. Addresses left by a
  session that ended abnormally can be removed with **Clean up**. On a DHCP adapter (Windows turns DHCP off as soon
  as an address is added by hand) the same address, gateway and DNS are kept during the session, and DHCP is
  turned back on afterwards.
- **Free play** (on by default): every copy starts in free play, and the debug menu options turned on in your
  client apply to every player.
- Optionally starts the Live Monitor (and the card server, if *Start card server with the game* is on).
- Needs EXVS Overlay 1.1.0 or newer (included): it gives each copy only its own controller.

### Programs
- Settings › Launcher › Programs: pick which **Live Monitor** the Play button starts — the game's own
  `vsac29_Release_LM.exe` or another one you add (for example LiteMonitor) — and switch between them with ◀ ▶.
- The same for the **card server** program. Auto finds `Server.exe` or `Server-Infinite\Server-Infinite.exe` in the
  game folder; Add… picks any other `.exe`.
- New option **Start card server with the game**: Play starts the card server first if it isn't running.

### Startup
- A loading splash (logo and a progress bar) shows while the launcher starts. The small white window that appeared
  before the launcher is gone: the main window only shows once the page is drawn.

## [1.1.0] - 2026-11-14
### Permissions
- The launcher no longer asks for administrator rights when it opens, and the game no longer runs as administrator.
  Only N2N needs them: Windows asks once when you connect, and a small helper runs `edge.exe`. Closing the launcher
  during a match still keeps N2N up until the game closes.

### Online
- The Online page has two tabs. **VPN / LAN** (the default) has a 3-step guide for playing over a VPN (Radmin VPN,
  ZeroTier, Hamachi, Tailscale...) or a LAN, and the network adapter and fixed IP for the Client and the Live Monitor
  (moved here from Settings › Advanced). **N2N** has the N2N connection, its log and the local card server.

### Controls
- Input tester in Settings › Controls: shows the game actions you press, for the keyboard and for each controller.
- Xbox controllers are also read through XInput when mapping buttons (DirectInput got no presses on some PCs).
- Fixed the bottom bar covering the Settings page when the right column is taller than the window.

### EXVS Overlay
- Bundles **EXVS Overlay 1.0.1** (DirectInput arcade sticks in the controller overlay and the menu, new arcade-stick look).

## [1.0.0] - 2026-11-14
First public release.

- A modern replacement for SnowLauncher: one exe in the game folder. It shares `SnowLauncher.ini`, so you can go
  back to SnowLauncher at any time.
- **Play:** Client, Live Monitor, or both, with quick window and resolution pickers and the status of the game,
  N2N and the local server.
- **Settings:** a game-menu style screen (Graphics, Gameplay, Controls, Account, Advanced, Launcher) with
  keyboard and controller navigation and auto-save.
  - All SnowLauncher resolutions and window sizes, with a recommended resolution for your monitor.
  - Keyboard for Client and Live Monitor, and controller mapping for both pads (XInput or DirectInput, with
    the game's own button layout or a custom one).
  - Card name, access code, card server (your own address, or Local with `Server.exe`), serial, region and
    opening skip.
- **Streamer mode:** hides the card server address and the access code.
- **Online:** N2N virtual LAN with a live log, and the local card server.
- **Mods:** opens the EXVSIB Mod Manager and can sync mods before playing.
- Bundles **EXVS Overlay 1.0.0** and installs, updates or removes it from Settings.
- Updates itself from the releases of this repo.
- English, Spanish, Simplified Chinese and Japanese.
