# The fixes ported from GH Metallica

**Status: working (2026-10-26; GH Metallica's of 2026-10-27 and 28 added on 2026-10-28: the profile following the
controller that starts the game, the screen effects' switches, the PC microphone, the menu bars beside the image; on
2026-10-29 a controller played as a guitar; on 2026-10-30 each controller's own layout and the whammy bar's
calibration, V-Sync in step with the display, the music kept with the notes after stutters, low latency audio; on
2026-11-04 the audio on slower PCs; on 2026-11-05 V-Sync with G-Sync, Alt+Tab, the guitars' strings above 60 FPS, the
physics' step, each slot's kind of controller, Shift / Ctrl / Alt and the F keys on the keyboard's controls; on
2026-11-13 the game's debug menu, skipping the videos at the start, drums on five or four lanes, online play, the red
border and the tap notes' trail at ultrawide, the mouse cursor, Settings > Audio and the graphics card; on 2026-11-27
the Mods tab, frame rates from 72 to 1000, Star Power by Select at every frame rate, the singer's wave at ultrawide,
drums on five lanes, D3D's fence stamps and the inline Interlocked operations).** Guitar Hero: Van Halen is Guitar Hero: Metallica's engine (the executable
`gh4_3_Final.exe`, Metallica's `gh4_1_burn_Final.exe`; both XDK 2.0.7978): its first boot had GH Metallica's problems
(five cores busy in the menus, among others). GHMetalRecomp's fixes were copied with their names changed and every
address translated: a function matcher over both executables' instruction indexes found each hooked function, and every
hook lands on the same instruction (two of them with a different structure offset in that instruction: the place, not
the registers it reads). Data moved by `+0x1FE80` in `.data` and about `+0x1FDD0` in `.rdata`.

Checked here: the menus and a song at 60 FPS with sound, the CPU, the song clock, quitting from the main menu,
ultrawide on both renderers; Gustavo tried it (2026-10-26). Each section says what the fix does and how to turn
it off; the investigations (the measurements, the evidence) are in GHMetalRecomp's `docs/` and `CLAUDE.md`.

## The threads' waits (CPU)

**Symptom:** about five cores at 100 % in the menus (4.9 measured here). **Cause:** the game's threads wait by checking
a condition again and again, which costs nothing on the console: the job system's three workers (an empty queue,
`sub_8243AF38`), the main thread at the start of each frame (`sub_822F6410`, `sub_822F2A98`), the render thread waiting
for the vertical blank (`sub_82431C58`), the main thread waiting for a group of jobs (`sub_822CC700`), and the D3D
library's waits for the GPU (`sub_821D7378`). **Fix:** `src/thread_waits.cpp`, seven hooks: a wait spins briefly, then
sleeps; the workers block on the job event the game pulses, the render thread sleeps until shortly before the vertical
blank it waits for. Measured: the menus 0.35 cores, a song 1.06 cores at 60 FPS. **Off:** `ghvanhalen_wait_smart =
false` (slices only), `ghvanhalen_wait_spin_us` / `ghvanhalen_wait_sleep_us`.

The generated code also keeps the registers in local variables (the codegen's `*_as_local` options, as GH Metallica:
setjmp `sub_82541C40` and longjmp `sub_82541700`, used only by libjpeg and libpng, share their registers;
non-volatile vector registers stay in the context because this compiler passes values in them).

## The audio drifts out of sync during a song

**Cause:** the engine's timer divides the timebase by its frequency, replacing 50,000,000 by 49,875,000 (the old
consoles' real timebase); ReXGlue's timebase runs at 50 MHz, so the game's clock ran 0.25 % fast and the audio fell
behind the notes. **Fix:** `src/timer.cpp`, a hook in `sub_822E2C58` (0x822E2CF8) keeps the reported frequency.
**Off:** `ghvanhalen_timer_fix = false`. `ghvanhalen.toml` also sets `audio_maxqframes = 4`, the SDK's shortest output
queue (21 ms less audio delay).

**After a stutter** (GH Metallica's of 2026-10-30, its `docs/song-stutters.md`): the notes follow real time, the music
the frames of sound played, so a thread held up on the PC left the music behind the notes until a pause (in GH
Metallica, FMOD's mixer 150 ms late every 5 s: 1.5 s behind after a minute). Three fixes, measured there with stalls
forced on purpose:
- `src/fmod_mix.cpp`: FMOD's polled output (`sub_82291F38`) is updated on the SDK's audio worker right after each frame
  the game's render client (`sub_8223A3B0`) reads (the same code as GH Metallica's, 0x11978 further), so a late FMOD
  thread loses no block (+1495 ms -> +1.2 ms). **Off:** `ghvanhalen_fmod_on_audio_thread = false`.
- `audio_keep_time = true` (SDK change 62): silence played for a late frame is made up by dropping as many of the next
  ones, a short skip in sync (the audio worker 30 ms late every second: +819 ms -> +0.6 ms). **Off:** `false`.
- `audio_thread_priority = true` (SDK change 63): the audio threads in Windows' "Pro Audio" class. **Off:** `false`.

**Crackling, or the sound muting with low latency audio, on slower PCs** (GH Metallica's of 2026-11-04, its
`docs/audio-crackling.md`; a GH Metallica player's report): the audio calls were spaced at least 3 ms apart
(`audio_callback_min_interval_us = 3000`, below), so a frame of sound (5.3 ms) took its work plus 3 ms, and past about
2.2 ms of work the sound never kept up: hundreds of short gaps a second on the normal output, and on the low latency
one the catch-up dropping the frame the device waited for, a silence that fed itself. Now
`audio_callback_min_interval_us = 0` (FMOD mixes on the audio worker, so the spacing protects nothing; a
`ghvanhalen.toml` that still has `3000` is changed once at startup, a value chosen by hand stays), and SDK change 69:
the catch-up never drops a frame the device is about to take. Measured in GH Metallica with its audio thread made
slower on purpose: 3401 gaps in 40 s before, none after; a 150 ms hold-up costs 138 ms of sound once (400 ms and more
gaps before).

## Low latency audio

**Off by default** (GH Metallica's of 2026-10-30, its `docs/audio-latency.md`; SDK change 64): GH Van Halen Launcher's
Settings → Game → Low latency audio (`audio_wasapi_exclusive`) takes the output device in exclusive mode (WASAPI),
past Windows' audio engine, with 10 ms kept in the device's buffer (`audio_wasapi_exclusive_buffer_ms`) and 2 of the
game's frames queued instead of 4 (`audio_wasapi_exclusive_queue`). Measured in GH Metallica on a Focusrite Scarlett
2i2, from the game's frame to the driver playing it: 77 ms shared, 20 ms exclusive. Other programs cannot play on that
device while the game runs; when it is busy or refuses, the shared output is used (the log says which). Calibrate the
audio again after turning it on or off.

## V-Sync

**On by default** (GH Metallica's of 2026-10-29 and 30, its `docs/vsync.md`): GH Van Halen Launcher's Settings →
Graphics → V-Sync writes NativeXRenderer's `native_x_renderer_present_mode` (`"vsync"`: FIFO, D106/D107; `"immediate"`
for a G-Sync or FreeSync display) and the SDK's `vblank_follows_display` (change 61): the game's vertical blank, its
clock for frames, follows the monitor's where the frame rate is the refresh rate or a whole fraction of it, so the
game never runs ahead of the display. Measured in GH Metallica at 160 FPS on a 160 Hz display: 4 ms from present to
display, no frame dropped (NVIDIA's MAILBOX queued three frames: 16-19 ms); at 60 FPS on a 60 Hz display a steady
16.5 ms, presents 99.8 % regular. Calibrate the video again after changing it.

**With G-Sync or FreeSync** (GH Metallica's of 2026-11-04, its `docs/vsync.md`; Gustavo's frame time graph showed a
saw tooth for a few seconds, then even, over and over, at 120 Hz on a 4K TV and at 160 on a monitor): the SDK keeps its
own timer for a variable refresh rate display (its vertical blanks follow the game's frames), and that timer ticked 6
to 10 ms apart at 120 Hz (a millisecond's sleep at a time) at the panel's maximum, so frames now and then waited in the
swap chain's queue. SDK change 70: a high resolution timer and `vblank_timer_spin_us = 700` (ticks 8.33-8.38 ms apart),
and on such a display the timer 0.25 % under its exact refresh rate (119.70 at 120); the render thread wakes on events
the game's vertical blank and swap callbacks set (`src/thread_waits.cpp`, hooks at 0x822E2954 in `sub_822E2920` and
0x822E29A4 in `sub_822E2968`), within microseconds of the tick. With V-Sync off, the game runs 0.25 % under the
display's exact rate when the frame rate chosen is that rate (`src/options.cpp`; at the round 160 a G-Sync monitor at
159.962 Hz tore). Gustavo, in GH Metallica: the saw tooth gone. **Off:** `vblank_timer_spin_us = 0` (the spin).

**Alt+Tab from fullscreen** closed GH Metallica (NativeXRenderer D125): minimized, the renderer kept drawing frames but
ended none, and its memory for uploads ran out within two seconds in a song. Those frames are ended now.

## Noise instead of music, and the songs' tracks

The game's audio library (FMOD) mixes when its read position moves to the next block of a short ring, and the songs are
several stereo streams interleaved packet by packet in one XMA file. Both are SDK options set in `ghvanhalen.toml`:
`audio_callback_min_interval_us` (3000 until 2026-11-04: the audio output called at the console's pace, without which
FMOD's own thread missed blocks and the menu music was noise; 0 since FMOD mixes on the audio worker, above) and the SDK's XMA decoder carrying each packet's skip count into the next buffer (always on; without it only the
guitar and the kick drum are heard).

## The guitar and the keyboard

- The game tells controllers apart by their XInput subtype: `gamepad_subtype = 6` reports a gamepad as a guitar
  (with a gamepad's subtype the game asks for a microphone).
- A guitar's whammy bar reads 0 until it is first moved, which the game takes as 43 % pressed:
  `guitar_whammy_rest = true` reports it at rest until then.
- The keyboard as a guitar (`mnk_mode`): frets D F J K L, strum the arrow keys, Star Power Space; GH Van Halen
  Launcher's Keyboard page changes them. Its switch to strum on each fret (`mnk_tap_target = "dpad_down"`) is active
  only in a song (`src/keyboard.cpp`, a hook at `sub_82148478`).
- A controller playing guitar (GH Metallica's of 2026-10-28, SDK change 57): its frets (A, B, Y, X, LB) can strum as
  they are pressed too, with the same switch on each controller's page of the launcher's Controls tab
  (`gamepad_tap_target`; `gamepad_tap_sources` in `ghvanhalen.toml`), under the same gate. Its whammy bar, the right
  stick, acted 43 % pressed on every sustain (a centred stick is 0, and the game's bar rests at -0.76 of the axis):
  `gamepad_whammy_rest = true` makes the bar at rest while the stick is centred, and fully pressed with the stick
  pushed to either side; the keyboard's Right arrow the same. **Off:** the switch, or `gamepad_tap_target = ""`;
  `gamepad_whammy_rest = false`.
- Each slot's kind of controller follows the one played (GH Metallica's of 2026-11-03, its `docs/controller-kind.md`, a
  player's report: the keyboard playing guitar while the first controller was set to sing made the keyboard's player
  the singer). The game asks a port for its kind only when its controller connects, and the keyboard shares slot 0
  with the first controller: when the SDK (change 66) finds the slot played on another kind, a hook at the entry of
  the port's update (`sub_823B0680`) has the game ask again, outside a song (`src/players.cpp`). **Off:**
  `ghvanhalen_kind_follows_controller = false`.
- Shift, Ctrl and Alt can be keys of their own on the keyboard's controls, each side separate (Left Alt as Star Power;
  SDK change 67), and F1-F12 too: the SDK's developer keys are off (`debug_hotkeys = false`, SDK change 68; the
  launcher's Settings > Game > Debug keys turns them on), and a key on a control plays only that control (GH
  Metallica's of 2026-11-03, two players' requests; its `docs/keyboard-keys.md`).
- Third-party guitars (GH Metallica's of 2026-10-29, reported with CRKD guitars; SDK changes 59 and 60, RecompLauncher
  3.4): each controller keeps its own assignments, by its serial number or GUID (`gamepad_device_remap`; a guitar and
  an Xbox 360 controller shared one layout); while the launcher waits for a button a trigger counts only once pressed
  past 90 % from released (a guitar's accelerometer is on its triggers, at half when still); a gamepad whose right
  stick's X rests at -32768 is a whammy bar, not a stick pushed all the way; and the Controls page's Whammy bar row
  shows how far the game reads the bar, with a calibration (push the bar all the way, hold, let go:
  `gamepad_whammy_calibration`). **Off:** Reset on the row.

## A second controller

Start on a controller other than the first left an empty screen: the game asks that controller to sign in
(`XamShowSigninUI`) and waited for it forever. `signin_ui_cancel = true` answers as a cancel does on the console: the
game shows its "not signed in" message, and Continue without saving goes on.

Since 2026-10-28 (GH Metallica's of 2026-10-26) the profile follows the controller that starts the game, as on the
console: while the title screen is shown (`src/players.cpp`, from the quit prompt's frame hook that finds the title's
text), the SDK swaps the controller that presses a button with the first one, so it plays with the profile and its
saves (the log: "The controller in slot 1 pressed first: it is now slot 0, the profile's"). The other controllers are
the profile's guests (`signin_guests = true`, "Name (1)"): signed in, with the game's default settings and no saves.
**Off:** `--ghvanhalen_profile_follows_press=false` (the first controller connected plays with the profile),
`signin_guests = false` (the "not signed in" message again).

## Frame rates above 60

**Experimental.** `ghvanhalen_frame_rate` (60, 120, 144, 160, 165, 240; the launcher's frame rate row) sets the
refresh rate the game paces itself by; its clock is real time, so the songs keep their speed. What counted frames
assuming 60 a second is corrected by `src/framerate.cpp` (`ghvanhalen_frame_rate_fix`, on): the vblank clocks
(`sub_824C7020`, `sub_822E2A80`), the scripts' `Wait N gameframes` (`sub_8243F418`, `sub_8243F468`, `sub_8243F768`), the
button presses the scripts poll every few frames (`sub_823AE218`, the script function ControllerMake `sub_823C97D8`),
the whammy on a sustain (`sub_82153B88`, `sub_82156AF8`, `sub_82156CD8`: 5 frames become 5/60 s) and the loading
screens' spinning icons (`sub_824D5508`, `sub_8240DAA0`, `sub_824D5880`). Star power's drain (script `0x74B936AB`)
is not held to 60 passes a second, as it takes the frame's time off the meter each frame: held, star power lasted
160 / 60 times as long at 160 FPS (Gustavo, 2026-10-27). Nor is the band's strings' placing (script `0x827BA6B0`,
`BandManager_PrepareBandForRender` then `Wait 1 gameframe`; GH Metallica's of 2026-11-04): held, the strings were
placed every second or third frame at 120 or 160 FPS and stayed where the guitar had been in between, shaking around
a moving guitar. Placed every frame, their vibration (62 Hz, which 60 FPS shows as a 2 Hz wobble) is kept to that
wobble and its fade to 0.99 per 60th of a second (hooks at 0x82132608 in `sub_82132588` and 0x8212D44C in
`sub_8212D410`). Havok's world, stepped by a fixed 1/60 s each frame (`sub_823CA210`), is stepped by the frame's own
time above 60 (hook at 0x823CA25C). Nor is `button_checker` (script `0x716BADDC`, through `sub_82158260`; GH5's of
2026-11-05): each pass lowers the fret heads, risen after a hit, by the frame's time; held, they fell back in 0.27 s
instead of 0.1 s at 160 FPS (measured in GH5; passes a second at 160 FPS: 160 here, 60 held). **Off:** 60 in the launcher.

GH Metallica's of 2026-11-27 (GH Warriors of Rock's): the row also offers 72, 75, 90 and 100, and, experimental with
V-Sync off, 300, 360, 480 and Unlimited (1000 Hz); with V-Sync on a rate above the display's runs at the display's
(`src/options.cpp` logs it). Star Power by Select: the script `check_for_star_power` reads Select as a one-frame press
through `check_for_star_power_CFunc` (`sub_821AD530`, GH Metallica's `sub_8219BD68` instruction for instruction) once a
game frame, so above 60 FPS a press often fell in a frame it skipped; it is given those presses as ControllerMake is
(hooks at its entry and its three exits). `begin_song_after_intro` (`0x647F97EE`), which unpauses the music when the
song's clock reaches its start, runs every frame (held, the music started up to 16.7 ms late). Not played here yet.

## The crowd's claps on star power

The crowd claps on the beat while star power is on, but late by the player's audio calibration (the music moves with
it, the claps do not; also on the console). The claps come from a script run on each fretbar event, which waits 0.18 s
first: `src/crowd.cpp` (a hook in the script function Wait, `sub_823A5518`) takes the calibration off that wait, read
from the game's globals (0x9D1315C9 less 0xEFEE50D3). Checked in GH Metallica by Gustavo (104 ms of calibration); here
the same scripts and globals. **Off:** `ghvanhalen_crowd_claps_fix = false`.

## Ultrawide

The same as GH Metallica's (`src/widescreen.cpp`, 8 hooks): every 16:9 perspective is widened by the screen's factor
when the engine builds it (`sub_823688F8`, Hor+), and the 2D layer (sprites, text, the highway's board, the tails, the
hit sparks, the loading screens, the clip windows) is narrowed to 16:9 in the center; outside a song black bars cover
the sides. With NativeXRenderer the image is rendered at the screen's aspect ratio, or at another one (16:9, 21:9,
32:9; NativeXRenderer D104, `native_x_renderer_aspect`, the launcher's image format), and the menus' bars are placed
at the sides of the image, not of the window. **Off:** 16:9 in the launcher
(`ghvanhalen_ultrawide = false`); `ghvanhalen_ultrawide_hud = false` stretches the 2D layer; `ghvanhalen_menu_bars =
false` shows the room behind the menus at their sides.

Two more from GH Metallica (2026-11-13): in a song, a 2D overlay over the whole screen (the red border while the band
is failing) covers the whole width instead of a red frame around the middle 16:9 (the sprite hook leaves the pieces of
such an overlay as they are; `ghvanhalen_ultrawide_overlays`), and the trail that joins tap notes follows its highway
(`GHVanHalenTapTrailHook`, 0x821C8A14 in `sub_821C82E8`: its control points are the gems' screen positions, which were
never narrowed). Neither seen in this game yet.

The singer's wave (GH Metallica's of 2026-11-27; reported by players of every Guitar Hero at 21:9): the vocal
highway's pitch line ended left of the ball and its hits sat left of their notes. `sub_821C7800` (GH Metallica's
`sub_821B5EC8`, 697 / 697 instructions) draws it as the tap trail is drawn; `GHVanHalenVocalWaveHook` (0x821C808C)
narrows its control points (copied to 0x82A3DB60, their count at [0x82843148]) and `GHVanHalenVocalWaveEndHook`
(0x821C7FE8) the now line's x where it ends. Not seen in this game yet.

## Turning off the screen effects

**Options, all on by default** (GH Metallica's of 2026-10-28): the engine's screen effects work on the 3D image (the
note highway and the HUD are drawn after them), and its final composite (`sub_825311C8`, the same code as GH
Metallica's) applies six of them in one pass, by a mask with a bit each. `src/screen_fx.cpp` (a hook at `0x825313F0`)
takes the bits of the effects turned off out of that mask: `ghvanhalen_fx_bloom`, `_depth_of_field`, `_grain`,
`_color`, `_vignette` and `_ink` (the ink blotches a song adds in GH Metallica; not seen in this game yet). With the
color correction off the grain is off too (that pass also tones it down). GH Van Halen Launcher's switches are under
Settings → Graphics; the F4 settings overlay applies them at once.

## Singing with a PC microphone

**Experimental, not tried in this game yet** (GH Metallica's of 2026-10-28, where Gustavo sang and scored). The game
looks for an Xbox 360 USB microphone; the SDK answers with a recording device of the PC (`usb_microphone_1`, SDK
change 55; `usb_microphone_1_gain = -12` in `ghvanhalen.toml`, as a PC microphone at full level also hears the room),
and the singer's controller gets an ordinary gamepad's subtype, which the game gives the vocals, while the others are
guitars (`gamepad_device_subtypes`, change 56). GH Van Halen Launcher's Controls tab sets both: the Microphone under
the keyboard (device, channel, gain, level) and each controller's Instrument row (Guitar or Vocals). **Off:**
`usb_microphone_1 = ""` (the default: the launcher's Microphone: None).

## PS3 guitars and a guitar's tilt

SDK changes 71 and 72, RecompLauncher 3.12 and 3.13. `guitar_ps3_protocol = true`: a PS3 Guitar Hero guitar (a CRKD guitar on
its P3 setting too) has its yellow and blue put right and its whammy bar at rest. The launcher keeps every controller open
and assigns any axis to the whammy bar and to the tilt. Not tried with those guitars here. **Off:**
`guitar_ps3_protocol = false`.

## Quitting from the main menu

B on the title screen or the main menu asks whether to quit (A quits, B cancels): `src/quit_prompt.cpp`, a hook in the
main thread's frame (`sub_822F6410`) looks up the title's and the main menu's screen elements (the same names as GH
Metallica's) in the element table at `0x82ACF978`.

## Language

The game has no language menu: it picks its text pack from `XGetLanguage` (French, German, Italian, Spanish, English
otherwise). The launcher's language row sets it.

## The job queue's lock and wake-ups (2026-11-08, from GH Metallica)

GH Metallica's trace of a song at 160 FPS (its `docs/cpu-usage.md`): the main thread and the three job workers slept
and woke each other tens of thousands of times a second on the job queue's critical section, which the game creates
with no spin count, and each job queued woke all three waiting workers (a pulse of a manual-reset event) for one of them
to take it. The same engine here, so the same two fixes:
- `critical_section_spin_us = 20` (the SDK's change 75, set in `src/startup.cpp`): a thread finding a game lock taken
  watches it for up to 20 us before it sleeps. GH Metallica: 92,000 -> 31,300 switches a second, 1.84 -> 1.66 cores.
- `ghvanhalen_job_wake_one` (on; `src/thread_waits.cpp`, the job event's pulse hooked): one waiting worker is woken per
  job. GH Metallica: each worker 5,300 -> 3,400 wakes a second, 1.98 -> 1.84 cores.
Not measured here yet. Off: `critical_section_spin_us = 0`, `ghvanhalen_job_wake_one = false`.

## The game's debug menu

**Option, off by default** (GH Metallica's of 2026-11-11): the launcher's Settings → Game → "Game debug menu", or
`ghvanhalen_debug_menu = true`. The main menu gets a Debug Menu item ("MENÚ DE DEPURACIÓN") under the Music Studio, and
the pause menu one too: Neversoft's debug menu (Unlock All, Test Song, Repeat Last Song, Settings with Toggle Bot /
Show Song Time / Change Venue / Select Slomo, Character Select, Skip Into Song, Play Credits, ...; its texts in
English, some items need the developers' tools). GH Metallica's `docs/debug-menu.md` describes it.
`src/debug_menu.cpp`: the script global `enable_button_cheats` reads as 1 only in the scripts that build the main menu
and the pause menu, so the development shortcuts the same global turns on (songs unlocked or completed from the
setlist and the gig posters) stay off. This game's main menu also asks `enable_debug_menus`, which its `guitar_startup`
sets to 0 on the disc as well (GH Metallica's leaves it at 1): it reads as 1 in the main menu's script too. Hooks: the
interpreter's two expression evaluations in `sub_822E1468` (0x822E1638 / 0x822E1640, 0x822E194C / 0x822E1950) and the
`$name` resolve at the entry of `sub_822CEBB8`. Checked: the item in the main menu, the menu opened.

## Skipping the videos at the start

**Option, off by default** (GH Metallica's of 2026-11-11): Settings → Game → "Skip the intro videos", or
`ghvanhalen_skip_intro = true`. After its legal notice (6 s more once loaded) this game plays five videos: Activision's,
RedOctane's, Neversoft's and Underground Development's logos (`ud_logo_720p`, not in GH Metallica), then its intro.
`src/intro.cpp` makes the script function PlayMovie (hook 0x823E2DF0 in `sub_823E2D70`) find none of the five the
first time each is asked for, so each boot state moves on at once, and the legal notice's wait is 0 (the hook on
Wait's seconds branch, 0x823A574C, shared with the crowd's claps: now `GHVanHalenScriptWaitSecondsHook` in
`src/crowd.cpp`). The log says "[intro] boot video '...' skipped" for each. Checked: the title screen as soon as the
game has loaded.

## Drums, five or four lanes

GH Metallica's of 2026-11-11 (SDK change 87, launcher 3.19.1; its `docs/drums.md`): Controls → a controller or the
keyboard → Instrument: Drums, then Drum kit: 5 lanes (Guitar Hero) or 4 lanes (the game's Rock Band highway, as a Rock
Band kit on the console). The same game code: `sub_823AFCB0` makes a drum kit (XInput subtype 8) the game's type 11,
`sub_823AFF60` turns it into 10 (five lanes) at its first state read unless its capability flags have bit 0, and
`UseFourLaneHighway` (`sub_8219B0F0` / `sub_8219AF80`) plays type 11 on the four-lane highway (`four_lane_highway`
in this game's scripts too). The keyboard's drum keys are its own (D F J K L, four lanes K green; Space the kick,
Backspace Star Power; `launcher/game.h`). Not played through a song here (nor in GH Metallica yet). **Off:**
Instrument: Guitar.

**Five lanes fixed (2026-11-27, GH Warriors of Rock's finding, ported through GH Metallica):** the game turns a kit
into five lanes only while it holds L3 (0x200 of the packed, active-low buttons, which the note above had read as RB):
every kit chosen as five lanes played four. `src/drums.cpp` (`GHVanHalenDrumKitLanesHook`, 0x823B02AC in
`sub_823AFF60`): a kit without the four-lane flag becomes type 10 at its first read, for good. **Off:**
`ghvanhalen_drum_kit_five_lanes = false`.

## Online play (experimental)

GH Metallica's of 2026-11-12/13: the game's online modes between friends through Steam, `docs/online-play.md`.

## The mouse cursor

Hidden over the game after 2 seconds without moving it (SDK change 103): `docs/mouse-cursor.md`.

## Settings > Audio and the graphics card

Launcher 3.19 (SDK changes 85 and 86; GH Metallica's `docs/audio-and-gpu.md`): Settings → Audio (the output device by
name, the channels, the volume, mute while another window is in front, low latency audio moved there from Game) and
Settings → Graphics → the graphics card. Nothing of the game's own: the SDK reads `audio_output_device`,
`audio_channels`, `audio_volume`, `audio_mute_unfocused` and `gpu_adapter`.

## The Mods tab (2026-11-27)

GH Metallica's of 2026-11-27 (GH Warriors of Rock's Mods, without the highway's pictures and mod packs): the note
highway's scale, length, perspective, style and opacity, the note effects, the whammy's sound, the track on a miss,
the infinite front-end and the sustain drop leniency, and the launcher's highway preview (Eddie Van Halen's highway).
`docs/mods.md` has each row and how it works. Every site is GH Metallica's instruction for instruction (fmatch over both
executables, then each hooked instruction and its registers compared), and this game's script data is GH Metallica's
(`guitar_tweaks.qb`'s highway structs and values, the HUD layouts `uidesc_hud_1g` / `uidesc_hud_1g1v` byte for byte).
Built, not played here yet. **Off:** each row at its console value (all of them by default).

## D3D's fence stamps (2026-11-27)

GH Metallica's of 2026-11-16 and 27 (GH Warriors of Rock's): when SetStreamSource (`sub_821D62D8`), SetIndices
(`sub_821D6480`) or SetTexture (`sub_821D1340`) unbinds a buffer or a texture, D3D writes its fence into the resource's
header, on a page the renderers watch: each stamp faulted and made the page look changed. `src/fence_stamps.cpp` writes
it through the view of physical memory the watches do not protect (`hooks/draw_stamps.toml`: 0x821D6368, 0x821D64AC,
0x821D145C). In GH Metallica's song with NativeXRenderer: copies into its mirror 433 -> 125 a frame, its thread -27 %.
Not measured here yet. **Off:** `ghvanhalen_fence_stamps_unwatched = false`.

## The inline Interlocked operations (2026-11-27)

The XDK's inline Interlocked operations disable one core's interrupts around their reserved load and store; the code
generator turned each into the SDK's process-wide lock by default, which GH Warriors of Rock measured at 10.7 % of a
core at 60 FPS and 21.7 % at 120. `skip_msr = true` (`ghvanhalen_functions.toml`) leaves each one the host's atomic
operation alone, the console's meaning; recomp-tools' `tools/codegen/msr_sites.py` checks every site after each
codegen. Not measured here yet.

## NativeXRenderer's newer rows (2026-11-27)

The upscale point of GH Metallica (`p.upscale_resolve_caller`, the copy of the finished scene before the HUD,
0x82531594 here) lets NativeXRenderer find the 3D view from the draws, so the launcher offers what needs it: the 3D
scene alone drawn below the screen's resolution (and resolutions below 720 lines), ambient occlusion (radius 0.5, the
same engine's units) and texture detail. FSR 3.1 and DLSS stay out, as in GH Metallica (the stage ghosts at the camera's
cuts). A window that does not cover its display presents with MAILBOX under V-Sync (`native_x_renderer_window_present_mode`),
and a `textures` folder beside the executable replaces the game's textures by their hashes. Not seen here yet.

## Ambient occlusion without grain (2026-11-27)

GH Metallica's of the same day (NativeXRenderer D187, Rock Band 2's settings): without DLSS or FSR 3.1 XeGTAO's noise is
the same in every frame and only its spatial denoise removes it; two passes left grain on smooth surfaces in Rock Band
2. `src/startup.cpp`: four denoise passes (`native_x_renderer_ao_denoise = 4`), each blurring more
(`native_x_renderer_ao_denoise_blur = 0.5`, XeGTAO's 1.2), the strength 1.5 (`native_x_renderer_ao_strength`); above 60
FPS `src/options.cpp` has the noise change every frame (`native_x_renderer_ao_noise_moves`), which the eye averages
away. Not seen here yet. **Off:** `native_x_renderer_ao_denoise = 0`, `native_x_renderer_ao_denoise_blur = 1.2`,
`native_x_renderer_ao_strength = 1`.

## Light beams and haze not darkened by the ambient occlusion (2026-11-27)

NativeXRenderer D188 (on): the ambient occlusion is computed at the 3D
view's end, after the stage's light beams and haze, which write no depth: the occlusion of what is behind them
darkened the light itself (in GH Van Halen the crowd's silhouettes printed on a yellow beam, the band darkened under
the haze). NativeXRenderer now copies the view before each run of translucent draws and darkens only each surface's
own share of the light. Gustavo checked it in GH Van Halen's songs (2-3 copies a frame, no FPS change).
**Off:** `native_x_renderer_ao_spare_translucent = false`.

## The color correction off and NativeXRenderer (2026-11-27)

**Symptom:** with the color correction off, NativeXRenderer's ambient occlusion, its antialiasing (SMAA / FXAA) and the
3D scene drawn below the screen's resolution did nothing (found in GH Van Halen: its log's ambient occlusion line
"applied 0 times" with every effect off, every frame with the color on).

**Cause:** the color correction is the only effect that reads the finished scene, so the game copies the scene into a
texture (a Resolve) only inside that effect's branch of the final pass (`sub_825311C8`, bit 8 of the mask). NativeXRenderer
applies those three at that copy, the end of the 3D view; without the color pass there was no copy.

**Fix:** `src/screen_fx.cpp` (`ghvanhalen_fx_scene_copy`, on): with the color correction off while the game has it on, two
hooks still make the copy (0x8253153C, past the color pass's constants, to 0x82531564) and leave it unbound (0x82531594, on to
the composite at 0x825315EC): the image is the same as without the color pass. The ambient occlusion and the reduced
3D scene apply again; the antialiasing does not (it works on the copy, which the final pass without the color pass does
not read). **Off:** `ghvanhalen_fx_scene_copy = false`.

**Pending (Gustavo's option B):** the color pass kept with a neutral matrix (its three rows, `m_ColorTransform0-2`,
written as the identity after the game writes them): the same image as with the color correction off, and the
antialiasing back too.
