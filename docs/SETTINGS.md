# Settings, the launcher and the in-game menu

The program has one settings screen: the **launcher**, shown in the game's window before the game starts, and the
**in-game menu**, the same pages over the paused game (F1). It is drawn with Dear ImGui by the renderer, so it looks
and works the same with every graphics backend and on every platform.

This document describes, for players, the launcher's pages, the in-game menu, what the game does when its window is
not in front, the frame-rate counter, the graphics options, what applies when, the settings files key by key and the
command line; for developers, the code, how to add a setting, the in-game menu's pause, the development commands of
input scripts, the tests and every development switch (environment variable). The aspect ratio and the frame rate have
documents of their own (docs/WIDESCREEN.md, docs/FRAMERATE.md).

## For players

### The launcher

`ProjectZero.exe` opens the launcher. On the left are the pages, at the bottom **Start game** and **Quit**. Everything can
be done with the mouse, the keyboard (arrow keys / Tab to move, Enter or Space to press, Escape to close a list) or a
gamepad (D-pad or left stick to move, the bottom face button to press, the right one to go back). Your choices are
saved when you leave the launcher (Start game, Quit, or closing the window).

| page | what you set |
|---|---|
| Game | your disc image (Browse..., then it says whether it is F-Zero GX for the USA, GFZE01), the game data folder and whether the data is extracted there, **Extract the game data** (with progress; "Extract again" repairs a damaged data folder), the save folder (Open); at the end **When the game window is not in front**: the game keeps running (the default) or pauses (below, "When the game window is not in front") |
| Graphics | graphics API (Vulkan or OpenGL: Start game switches to it; the API in use is shown under it), window / fullscreen / borderless fullscreen, the window size, the display, vertical sync, the internal resolution (1x = the console's 640x480 ... 8x, or automatic from the window's height), smooth or sharp scaling, keeping the picture's shape or stretching it, the aspect ratio (the game's own, automatic = the window's shape, 21:9, 32:9: wider races, only in the game's own Wide Screen mode - choosing a wider aspect switches it on, asked again at every start until the game has saved it, and the game's Normal (4:3) wins otherwise, docs/WIDESCREEN.md) and the HUD position then (centered in the 16:9 middle, or at the screen's edges), the frame rate (60 as the console, or unlocked up to a limit: 120 ... 360 or the display's rate, docs/FRAMERATE.md), the frame-rate counter (shown or not, "FPS only" or "FPS + details", its corner of the window; below); **Anti-aliasing and sharpening**: edge smoothing, post-process smoothing (below, "Anti-aliasing"), sharpening; **Textures and models**: texture filtering, texture sharpness, anisotropic filtering, shadow quality; **Colour and effects**: brightness, console colours (0.4.0; below, "The other graphics options (0.4.0)") |
| Audio | volume, the sound card (the system's default device, which follows Windows' choice, or a device by its name: while that one is not connected the default device plays, and the sound moves back to it by itself when it is connected again (also one that was not connected when the game started); a line under the device says when the default device plays instead; a device that comes back under another name, for example in another USB port, must be chosen again), the latency (how far ahead the sound is prepared: less = sooner, more = fewer gaps) |
| Controls | **Older gamepads (DirectInput)** (off by default; on: generic PC gamepads in D-input mode, many arcade sticks, wheels and GameCube-to-USB adapters in PC mode and PlayStation 3 gamepads are found too - Xbox, PlayStation 4 / 5 and Switch Pro gamepads never need it; on some PCs it makes the controls pause for a moment when Windows reports a device change; docs/INPUT_AND_SAVES.md "Older gamepads"; while it is off a caption under it says which gamepads work without it, and a controller whose chosen gamepad is not connected and is a DirectInput gamepad says so on its tab); the four controller ports: plugged in or not, the keyboard, which gamepad (automatic = the next free one, none, or a particular one), every GameCube input (A B X Y Z Start, L and R, the D-pad, both directions of the control stick and the C-stick) with two keys and one gamepad input each: click and press the key, or the gamepad's button, stick or trigger (Escape: cancel, Delete: no binding); stick dead zone, how far stick keys tilt the stick, where L / R click, rumble and its strength (Test), reset to the defaults; on the right a live picture of the controller as the game receives it - move the mouse pointer onto it to test a gamepad's buttons: there they only light it up and do not navigate the menu or press a widget, and in the in-game menu Start does not close the menu (a hint under the picture says so; a pointer only left there while a gamepad moves to the page does not count, the mouse must move or click after the gamepad's last move) |
| Saves | the memory cards in slot A and B (folders of .gci saves; "No card" empties the slot), the size of new cards, how many earlier versions of every save are kept, **Restore an earlier version...** (the restore of docs/INPUT_AND_SAVES.md, in its own windows); **GameCube / Dolphin saves**: **Import .gci files... (experimental)** (saves of the US version made on a GameCube or in Dolphin, single `.gci` files, onto the memory card in Slot A; in its own windows; greyed out while the game runs or when Slot A has "No card"; [docs/INPUT_AND_SAVES.md](INPUT_AND_SAVES.md#importing-gamecube--dolphin-saves-experimental)) |
| Diagnostics | the session logs and the problem reports (Open), the problem report key, whether stall lines name other programs (`name_other_programs`, docs/DIAGNOSTICS.md "Stalls") |
| Hotkeys | the keys for the in-game menu (F1), the frame-rate counter (F10), fullscreen (F11) and the problem report (F12), and a gamepad's way to open the in-game menu (hold Back and press Start, or the Guide button) |
| About | the version and the licenses |

**First start**: on the Game page, Browse to your disc image, then **Extract the game data** (about 1.4 GB, under a
minute), then **Start game**. Start game stays greyed out while the data folder has no game data.

Every page's explanations are tooltips: rest the mouse on a setting's name (or on a checkbox) to read them; long ones
are wrapped at about 60 % of the window (at most 600 pixels at scale 1), so they never run off its edge. The bottom
bar's status line ("Changed. ...", what a switch did; errors stay, other messages for 8 s) sits beside **Show this
launcher at start** when it fits there in two lines, else on lines of its own above the bar; the bar's buttons stay at
its right end, whole, at every window size.

**Show this launcher at start** (bottom left) off: the game starts at once next time. To see the launcher again start
`ProjectZero.exe --launcher` (or set `show_at_start = 1` in `save\settings.ini`). Without game data the launcher always opens.

### The in-game menu

**F1** (the Hotkeys page can change it), or on a gamepad **hold Back and press Start** (Back is View on Xbox, Select /
Share on PlayStation, Minus on Nintendo gamepads; the Hotkeys page can choose the Guide button or none instead), opens
the launcher's pages over the game. Every connected gamepad moves in it (the D-pad or the left stick; the bottom face
button chooses, the right face button goes back), not only the one that opened it. The game is **paused** while the menu is open: the picture of the moment
stays behind the menu, the sound stops, the rumble stops, the game's clock stands still. **Back to the game**, F1,
Escape (when no list or question is open) or Start on a gamepad close it, and the game goes on from where it was
paused - a button still held then (the Start that closed the menu, the button that pressed "Back to the game") only
reaches the game after it was let go. The Start of **Back + Start** itself usually reaches the game too: the game
reads the gamepads at its own moment in each frame and mostly sees that press before the menu opens (always when Start
is pressed first and Back second). In a race the game's own pause screen then opens behind the menu and is still
there when the menu closes (Start again goes on with the race); on other screens it acts like a Start press. This is
known and kept as it is for now ([PROBLEMS.md P-970](PROBLEMS.md#p-970)); F1, and the Guide button when the Hotkeys page
chooses it, open the menu without it.

Everything that applies at once (the table below) does so while the menu is open: a new internal resolution, window
size or picture shape shows behind the menu at once, new controls work as soon as the menu is closed. Settings that
need a restart say "takes effect after a restart" next to them, and the bottom bar then offers **Restart now**: it asks
first (a race or cup in progress that the game has not saved is lost; the game's own saves are written by the game
when it says so), saves the settings, ends the program and starts it again (straight into the game when the game
data is there). **Quit** asks the same question and ends the program. Extracting the game data and restoring saves
are only possible in the launcher (the game reads those folders). When the menu closes, the session log gets one line
for every setting it changed in that visit (`menu: setting changed: settings.ini [game] when_not_in_front:
keep_running -> pause`; docs/DIAGNOSTICS.md); the launcher and the hotkeys (F10, F11) write no such lines. The time
the menu is open is not counted as the game's in the session log's stall, slow-frame and frame-rate lines.

### When the game window is not in front

The Game page's last setting (launcher and in-game menu): what the game does while its window is not in front -
another program's window has the keyboard (you switched to it with Alt+Tab or a click), or the game is minimized.
**Keep running** (the default) lets the game go on as it always did. **Pause** stops it the way the in-game menu does:
the picture of the moment stays in the window with a small notice ("Paused: the game goes on when its window is in
front again"), the sound and the rumble stop, the game's clock stands still. When the window is in front again (click
it, Alt+Tab back, or restore it from the taskbar) the game goes on exactly where it was (a gamepad button held all
the while still counts). Closing the window while the game is paused ends the game as always. The setting applies at
once; in settings.ini it is `[game] when_not_in_front = keep_running | pause`. Headless runs, scripted runs
(`--input`, `--frames`) and windows that are never shown never pause.

### The frame-rate counter

Graphics > Frame-rate counter > **Show**, or **F10** during the game (the Hotkeys page can change the key), shows a
small counter in a corner of the window - to see how the game runs at different places, resolutions and settings. It
is off by default; F10 switches it on and off at once, and the choice is remembered in `settings.ini` like the page's
own switch.

    144 fps
    game 60 · 2.7 ms · 3x · Vulkan

- **The big number**: the pictures shown in the window a second. With the frame rate "60 (as the console)" it is 60;
  with "Unlocked" it is the number of pictures with the in-between ones (e.g. 144 on a 144 Hz display).
- **The second line** ("FPS + details", the default; "FPS only" leaves it out):
  - **game**: the game's own frames a second - 60 (59.94, as the console) while the computer keeps up; lower means the
    game itself runs slower than on the console;
  - **ms**: the work of one game frame: the time between two game frames minus the time the game waited for the next
    one - the game's code, drawing the picture, the sound and (unlocked) the in-between pictures. The game keeps 60
    while this stays under **16.7 ms**; the further below, the more room is left (for a higher internal resolution or
    frame rate). (When the display is slower than 60 Hz with vertical sync on, the wait for the display counts too.)
  - the **internal resolution** the game is drawn at (1x = the console's 640 x 480; with a wider aspect ratio than 16:9
    the races get more pixels across: "3x (4x wide)"), the **anti-aliasing** when it is on ("MSAA 4x", "SSAA 4x" for
    supersampling, "FXAA", "SMAA", "MSAA 4x+FXAA": what the graphics card really runs - fewer samples than chosen when
    it offers fewer; "Anti-aliasing" below) and the **graphics API** (Vulkan or OpenGL).
- The numbers are averages over about half a second (they change twice a second and do not flicker).
- **Corner**: top left, top right (the default), bottom left or bottom right **of the window** - also when the picture
  has black bars, the counter stays in the window's corner. Its size follows the window's height (and the display's
  scaling): 17-pixel numbers up to a 900-pixel-high window, larger above. While a problem report's small coloured
  square shows (a few seconds after F12, in the picture's top right corner) and the counter would cover it, the
  counter moves just below it (above it in a bottom corner) and back afterwards.
- In the **in-game menu** the counter stays in its corner over the menu with the numbers of the moment the game was
  paused; its second line then says "paused". Changes of the switch, the detail and the corner in the menu show at
  once.
- It is only in the window: never in screenshots of problem reports, their small pictures, frame dumps or anything
  else the program saves; a problem report's `state.txt` has its last numbers in one line ("frame-rate counter: 143.9
  pictures a second, 59.94 game frames a second, 2.71 ms of work a game frame, internal resolution 3x, Vulkan (shown
  top-right, details)", or "off").
- What it costs: nothing while it is off. On, well under 0.1 ms per picture shown, with Vulkan and with OpenGL
  (measured 2026-11-02, below, "The frame-rate counter's code"; OpenGL cost about 1.5 ms per picture in races before
  the OpenGL backend got its own UI renderer, the same day).

### Graphics API

Graphics > Graphics API: **Vulkan** (the default) or **OpenGL** (4.1). Try OpenGL if the game does not start or shows
wrong pictures. Under the choice the page shows the API in use and the GPU.

- **In the launcher** the choice applies when you press **Start game** (it says "applies when you start the game"):
  the launcher is drawn with the API it started with; Start game then closes the renderer, makes the window again for
  the new API - at the same place and size, or in the same fullscreen mode - and starts the game on it at once. If the
  new API cannot start on this computer, the window is made again for the old one and the launcher stays open with a
  notice under its title ("OpenGL could not start on this computer (...): the game stays on Vulkan."); the choice goes
  back to the API that runs, and `settings.ini` keeps what it had: a choice is only saved when it started.
- **In the in-game menu** it takes effect after a restart: the page says "takes effect after a restart" and the bottom
  bar offers **Restart now**.

If the chosen API cannot start when the program starts (no Vulkan 1.3 driver or device, no OpenGL 4.1, or its window
cannot be made), the program starts with the other one, writes that into the session log and tells you once: under the
launcher's title, or - when the launcher is off - in a message box with **OK** (keep your choice: it is tried first
again next time) and **Use OpenGL / Vulkan from now on** (makes the API that runs your choice). The setting keeps
your choice. Only when neither API starts does the program stop with a message ("neither Vulkan 1.3 nor OpenGL 4.1 is
available").

That fallback is only for a player at the screen. **Headless and scripted runs** (`--headless`, `--input`,
`--frames N`: tests and development runs) never fall back: Vulkan (or the API `--renderer` names) is what they test, so
when it cannot start they write "Vulkan could not start: <reason>" to the error output and the session log and end
with exit code 1, without a message box. The launcher's test mode (`FZGX_LAUNCHER_TEST`, below) counts as a player.

`--renderer vulkan|opengl` chooses the API for one run over the setting (not saved, like the options below) and
never falls back: development runs and tests ask for exactly that API and stop with a message when it cannot start.

### Anti-aliasing

Graphics > Anti-aliasing and sharpening has two rows that work together (both **Off** by default; in the Picture
group until 0.4.0):

- **Edge smoothing** (`[graphics] edge_smoothing`): **Off**, **MSAA 2x / 4x / 8x** (multisampling: the edges of the
  3D models are drawn with 2, 4 or 8 samples per pixel) or **Supersampling 2x / 4x / 8x** (multisampling with every
  sample shaded: also the edges inside see-through textures such as fences, signs and plants; costs more). A graphics
  card that offers fewer samples gets the most it offers. Changing it remakes the picture buffers between two frames.
- **Post-process smoothing** (`[graphics] post_smoothing`): **Off**, **FXAA** (NVIDIA's FXAA 3.11, the fastest) or
  **SMAA** (SMAA 1x, keeps more detail). It smooths the finished picture, every edge at once, and softens text a little.

Both apply at once, also in the running game, and frame dumps and problem reports show them. A new choice needs a few
graphics programs ("pipelines") from the graphics driver, which can take up to a second the first time after a driver
update. With **Vulkan** they are made beside the game, and when the **in-game menu** closes after such a change the
game goes on only once they are ready (at most 2 seconds; "Preparing graphics..." shows over the greyed menu, which
takes no input meanwhile, when the wait is longer than a moment), so that the race does not freeze as it resumes. With
**OpenGL** the post-process smoothing's programs are made when the menu closes (a short pause the first time, without
a notice and without the 2-second limit; edge smoothing needs no new programs there). When the graphics card cannot
run a choice (not enough video memory for edge smoothing's buffers, or post-process smoothing's programs or textures
could not be made) the log says so, the picture stays without it, and the frame-rate counter shows what really runs.
Edge smoothing is tried again whenever the picture buffers are made again: after another internal resolution is
chosen, and after a change of the window's size only when that changes the picture's number of pixels (an automatic
internal resolution, or the automatic aspect ratio on a window wider than 16:9). FXAA and SMAA fail separately (SMAA
failing leaves FXAA usable).

What they cost (a race: grand_prix.txt race frames 5000..7500, Vulkan and OpenGL, internal scale 2 and 3; measured on
the test PC, with nothing else on the graphics card. The FXAA/SMAA times at 1280x960 /
2560x1920 are the GPU times of the smoothing pass alone (docs/RENDERER.md "Post-process
smoothing"). Vulkan's frame time in these runs also depends on how fast the graphics card clocks itself, so small
frame-time differences are not costs; details and how: docs/RENDERER.md "Anti-aliasing"):

| setting | Vulkan | OpenGL |
|---|---|---|
| MSAA 2x / 4x / 8x | GPU up to +0.2 ms a picture at 2x, +0.13 / +0.16 / +0.20 ms at 3x; the frame time stays | below +0.15 ms at 2x, +0.18 / +0.20 / +0.25 ms at 3x |
| Supersampling 2x / 4x / 8x | GPU +0.2 / +0.6 / +1.5 ms at 2x, +0.5 / +1.5 / +3.5 ms at 3x; frame time +1.3 ms with 8x at 3x, otherwise within +0.3 ms | +0.3 / +1.6 / +5.4 ms at 2x, +1.6 / +5.7 / +13.9 ms at 3x: 8x at 3x (17.5 ms a frame) is too slow for 60 pictures a second there |
| FXAA | GPU +0.03 ms a picture at 2x, +0.06 ms at 3x (+0.09 ms at 2560x1920); a race's frame time: no measurable change | +0.02 / +0.08 ms (1280x960 / 2560x1920); a race: no measurable change |
| SMAA | GPU +0.11 ms a picture at 2x and 3x (+0.2-0.25 ms at 2560x1920); a race's frame time: no measurable change | +0.04-0.08 / +0.21 ms; a race: +0.06 ms at 3x, nothing measurable at 2x |

On OpenGL nearly all of supersampling's cost is the see-through parts of the picture (effects, the HUD), and with
edge smoothing two identical runs can differ by a few levels in some edge pixels of them (not visible;
docs/RENDERER.md "OpenGL: a few edge pixels vary").

The console's own deflicker filter (a vertical blur made for TVs) is never used: the picture stays sharp
(docs/RENDERER.md "Display copies: the deflicker filter"; developers: `--deflicker`).

### The other graphics options (0.4.0)

Three more groups on the Graphics page (the rows of 0.3.0 keep their names; edge and post-process smoothing moved into
the first one). Every row is saved in `[graphics]` of `settings.ini`, applies at once - also in the running game, from
the in-game menu - and has a command-line switch for one run ("Command line" below). At their defaults the pictures
are those of 0.3.0, byte for byte.

**Picture**
- **Scaling into the window** (`smooth_scaling` with `scaling_filter`): **Smooth** (bilinear, the default), **Smooth
  and even (area)** (each window pixel is the average of the picture pixels it covers: no uneven lines or columns when
  the picture is shrunk a lot, e.g. a high internal resolution in a smaller window) or **Sharp (nearest pixel)**.

**Anti-aliasing and sharpening**
- **Edge smoothing** and **Post-process smoothing**: above ("Anti-aliasing").
- **Sharpening** (`sharpening`: Off, 5 .. 100 % in steps of 5): edges and fine detail stand out more; flat areas stay
  as they are and no bright or dark halos appear. It works on the picture in the window, so its strength is the same
  at every internal resolution.

**Textures and models**
- **Texture filtering** (`texture_filter`): **As the game asks (trilinear)** (the default: the game asks for linear
  filtering blended between the textures' detail levels), **Bilinear (detail levels not blended)** (a visible band
  where the level changes) or **Nearest (pixelated)** (the texels as squares up close). Only the 3D world's textures:
  menus, text, the HUD, movies and the textures the game point-samples itself stay as they are.
- **Texture sharpness** (`texture_sharpness`: -8 .. +8 quarter detail levels, 0 = as the game asks): sharper shows
  finer texture detail farther away (it may shimmer), softer smooths it.
- **Anisotropic filtering** (`anisotropic`): **As the game asks (4x on track surfaces)** (the default), **Off (1x)**,
  **2x**, **4x**, **8x** or **16x**: keeps the textures of surfaces seen at a flat angle (the track ahead) sharp.
  Values above what the graphics card offers are greyed out; the plain OpenGL 4.1 fallback has none (the row is greyed
  out: "not offered by this graphics driver"). A forced value also moves the detail level of textures seen head-on a
  little, differently per graphics API (Vulkan a little softer, OpenGL a little sharper; docs/RENDERER.md "Texture
  options").
- **Shadow quality** (`shadow_quality`): **Normal (follows the internal resolution)** (the default), **High (2x)** or
  **Very high (4x)**: the machines' shadows with 2 or 4 times the pixels a side (sharper edges, with detail levels so
  that a far shadow does not flicker); both also draw story chapter 2's boulder shadows at full instead of half
  resolution. The shadows stay the game's: hard-edged silhouettes seen from above. Video memory at the internal
  resolution 3x: about 24 MB (High) or 94 MB (Very high) for 30 machines, instead of 4.4 MB.
- At every quality the machines' shadows are drawn again when the shadow quality, the internal resolution or the edge
  smoothing changes during a race (also when an automatic internal resolution follows a new window size). Before 0.4.0
  a new internal resolution reached the shadows only at the next race.
- With **Vulkan** and edge smoothing on, High and Very high need a few more pipelines (the shadows are drawn without
  edge smoothing): they are made beside the game, and the in-game menu waits for them as for a new anti-aliasing
  ("Preparing graphics..." when it takes longer than a moment). OpenGL needs none.

**Colour and effects**
- **Brightness** (`brightness`: -50 .. +50 in steps of 5, 0 = as the game): the picture in the window brighter or
  darker; black and white stay.
- **Console colours** (`console_colour`): **Off (smooth)** (the default) or **6-bit with dithering, as the console**:
  the GameCube's 6-bit colours with its fine 2 x 2 dither pattern, one pattern cell per console pixel. An
  approximation: applied once to the copied picture, not to every pixel as the console draws it, so see-through layers
  and fog band a little less than on a GameCube.

Scaling, sharpening and brightness work on the picture in the window: frame dumps, the problem report's screenshot and
its pictures show the game's picture without them (the report's `state.txt` names every 0.4.0 option that is not at
its default). While the **Sharpening** or **Brightness** slider is held in the in-game menu, the menu turns mostly
see-through, so the paused picture behind it shows the change. The frame-rate counter's
details name a forced anisotropic filtering and a texture filter other than the game's ("... 3x · AF 16x · nearest ·
Vulkan"), only what really runs.

**The machines' detail in races (no option: the one change of the defaults in 0.4.0).** At a
race's start the game measures how long each machine model takes to draw and, when the sum is over its budget, draws
far machines simpler or not at all. The port now stores 0 for every machine, as every test run has always measured:
every machine gets the model its size on the screen asks for, and a race looks and sounds the same on every PC.
Before 0.4.0 a player's run measured the PC, so crowded races (a Grand Prix start, VS with 4 players) could look and
sound different from PC to PC. Developers: `--lod-costs measured` measures as 0.3.0 did.

What they cost (on the test PC, nothing else on the graphics card; a Grand Prix race with 30
machines at internal resolution 3x unless said; details and how: docs/RENDERER.md "Cost of the texture options and the
shadow pass" and "The window's picture and console colours: cost"):

| setting | Vulkan | OpenGL |
|---|---|---|
| Scaling: smooth and even (area) | GPU +0.014 / +0.018 ms a picture in a 21:9 window, about +0.04 ms at 3840x2160 | not measurable (in a race in a 1280x960 window: within the noise of about +-0.05 ms) |
| Sharpening 50 % | GPU +0.010 / +0.013 ms a picture in a 21:9 window, about +0.03 ms at 3840x2160; an image of the picture's size (11 MB for a 21:9 picture 1080 lines high, 33 MB at 3840x2160) | not measurable |
| Brightness | not measurable | not measurable |
| scaling, sharpening and brightness together | +0.026 / +0.041 ms a picture in a 21:9 window, about +0.1 ms at 3840x2160; GPU +0.016 / +0.024 ms a frame in the race (internal resolution 2x / 3x, a 1280x960 window) | not measurable (plain OpenGL 4.1: +0.08 ms, about the runs' own noise there) |
| Texture filtering, texture sharpness, anisotropic filtering up to 16x | nothing measurable | nothing measurable |
| Shadow quality High / Very high | nothing measurable; story chapter 2's boulders: +0.1 ms a frame (GPU +0.34 ms) | nothing measurable; the boulders: +0.64 ms a frame at 2x, +1.46 ms at 3x |
| Console colours | GPU +0.002 / +0.006 ms a frame (internal resolution 2x / 3x) | not measurable (also plain OpenGL 4.1) |

The window's options are paid for every picture shown, so with an unlocked frame rate for every in-between picture
too (all three at 144 pictures a second in a 21:9 window: about 6 ms of GPU time a second). A slower graphics card
pays more, about in proportion to the pixels.

### What applies when

| applies at once (also in the running game, with the in-game menu) | applies at the next start |
|---|---|
| window mode, window size, display, vertical sync, internal resolution, scaling, edge smoothing, post-process smoothing, sharpening, texture filtering, texture sharpness, anisotropic filtering, shadow quality, brightness, console colours, picture shape, aspect ratio (the game's Wide Screen option: at the game's next menu or scene change), HUD position, frame rate and its limit, the frame-rate counter, volume, sound card, sound latency, controllers, older gamepads (SDL's gamepads start again: the gamepads come back within a moment, about 0.4 s when DirectInput is switched on), memory card slots (like pulling a card out), backups kept, hotkeys, naming other programs in stall lines, when the game window is not in front, "show at start" | graphics API (in the launcher: at Start game), disc image, game data folder (the size of new memory cards: the next card made) |

The 0.4.0 options in the in-game menu: scaling, sharpening and brightness change the paused picture behind the menu
at once (they work on the picture in the window); texture filtering, sharpness and anisotropic filtering, the shadow
quality (the shadows are drawn again) and console colours change the game's next picture, so they show when the game
goes on (the paused picture is the last one the game made).

### Files (in the save folder, `save` next to the program unless started with `--save FOLDER`)

| file | content |
|---|---|
| `settings.ini` | everything of this program: `[launcher]`, `[game]`, `[graphics]`, `[audio]`, `[controls]` (`older_gamepads`; since 0.2.1), `[hotkeys]`, `[diagnostics]` (each key has a comment) |
| `input.ini` | the controllers (docs/INPUT_AND_SAVES.md "input.ini") |
| `memcard.ini` | the memory card slots and the backups kept (docs/INPUT_AND_SAVES.md "memcard.ini") |

All three are plain text and can be edited while the program is closed; a value out of range is corrected, a missing
key takes its default, a deleted file means the defaults.

#### settings.ini, key by key

The keys of `src/app/settings.cpp` (`fields()`; the file's comments say the same). On / off keys are written as `1` /
`0` (`true`, `yes`, `on` and `false`, `no`, `off` are read too). The ctest `docs_check` keeps this table
complete.

| section | key | values (default) | what it sets |
|---|---|---|---|
| `[general]` | `version` | a number (2) | the file format's version, written by the program (an older file is converted when it is read) |
| `[launcher]` | `show_at_start` | 0 / 1 (1) | the launcher opens at every start (`--launcher` / `--no-launcher` decide for one run) |
| `[game]` | `disc` | a file (empty) | your disc image, the one the game data is extracted from (takes effect at the next start) |
| `[game]` | `data_dir` | a folder (empty: `data` next to the program) | the extracted game data (takes effect at the next start) |
| `[game]` | `when_not_in_front` | `keep_running` / `pause` (`keep_running`) | what the game does while its window is not in front or is minimized: it keeps running, or it pauses until the window is in front again ("When the game window is not in front" above; applies at once; an older file without the key = `keep_running`) |
| `[graphics]` | `backend` | `vulkan` / `opengl` (`vulkan`) | the graphics API ("Graphics API" above) |
| `[graphics]` | `window_mode` | `windowed` / `fullscreen` / `borderless` (`windowed`) | fullscreen = the display's own mode, borderless = a window that covers the display |
| `[graphics]` | `window_width`, `window_height` | 320 .. 16384, 240 .. 16384 (1280, 960) | the window's size in windowed mode, in pixels |
| `[graphics]` | `display` | 0 .. 63 (0) | 0 = the primary display, else its number in the list |
| `[graphics]` | `internal_scale` | 0 .. 8 (2) | the internal resolution, N x 640x480; 0 = automatic, from the window's height |
| `[graphics]` | `vsync` | 0 / 1 (1) | wait for the display's refresh (no tearing) |
| `[graphics]` | `smooth_scaling` | 0 / 1 (1) | 1: the picture is scaled into the window smoothly, 0: sharp (the nearest pixel) |
| `[graphics]` | `scaling_filter` | `bilinear` / `area` (`bilinear`) | with `smooth_scaling = 1`: bilinear, or area ("Smooth and even": each window pixel the average of the picture pixels it covers) |
| `[graphics]` | `stretch` | 0 / 1 (0) | 1: the picture fills the window, 0: its shape is kept (black bars) |
| `[graphics]` | `edge_smoothing` | `off`, `msaa2`, `msaa4`, `msaa8`, `ssaa2`, `ssaa4`, `ssaa8` (`off`) | multisampling or supersampling of the 3D models' edges ("Anti-aliasing" above) |
| `[graphics]` | `post_smoothing` | `off`, `fxaa`, `smaa` (`off`) | smoothing of the finished picture; works together with `edge_smoothing` |
| `[graphics]` | `sharpening` | 0 .. 100 (0) | sharpening of the picture in the window, in % (0 = off) |
| `[graphics]` | `texture_filter` | `game`, `bilinear`, `nearest` (`game`) | the 3D world's textures: as the game asks (trilinear), the detail levels not blended, or pixelated up close |
| `[graphics]` | `texture_sharpness` | -8 .. 8 (0) | the textures' detail level in quarter levels: sharper above 0, softer below |
| `[graphics]` | `anisotropic` | `game`, `1x`, `2x`, `4x`, `8x`, `16x` (`game`) | anisotropic filtering of the 3D world's textures (`game`: 4x on track surfaces, as the game asks) |
| `[graphics]` | `shadow_quality` | `normal`, `high`, `very_high` (`normal`) | the machines' shadows: following the internal resolution, 2x or 4x |
| `[graphics]` | `brightness` | -50 .. 50 (0) | the picture in the window darker or brighter; black and white stay |
| `[graphics]` | `console_colour` | `off` / `on` (`off`) | the console's 6-bit colours with its dithering (an approximation) |
| `[graphics]` | `aspect_ratio` | `game`, `auto`, `21:9`, `32:9`, `W:H` or a number (`game`) | wider races, only in the game's own Wide Screen mode (docs/WIDESCREEN.md) |
| `[graphics]` | `hud_position` | `centered` / `edges` (`centered`) | with a wider aspect ratio: the race's HUD in the 16:9 middle, or at the screen's edges |
| `[graphics]` | `wide_screen_request` | `none` / `pending` (`none`) | the program's own note, not a choice: a wider aspect ratio was chosen and the game has not saved its Wide Screen option on yet |
| `[graphics]` | `frame_rate` | `fixed60` / `unlocked` (`fixed60`) | 60 pictures a second as on the console, or more (the game still runs at 60; docs/FRAMERATE.md) |
| `[graphics]` | `frame_rate_limit` | 0, 30 .. 1000 (0) | with `unlocked`: pictures a second at most; 0 = the display's refresh rate |
| `[graphics]` | `fps_counter` | 0 / 1 (0) | the frame-rate counter in a corner of the window |
| `[graphics]` | `fps_counter_detail` | `fps` / `details` (`details`) | only the pictures a second, or also the game's frames a second, the work per game frame, the internal resolution and the graphics API |
| `[graphics]` | `fps_counter_corner` | `top-left`, `top-right`, `bottom-left`, `bottom-right` (`top-right`) | the window's corner of the frame-rate counter |
| `[audio]` | `volume` | 0 .. 100 (100) | the volume of the sound, in % |
| `[audio]` | `device` | a sound card's name (empty: the system's default) | the sound card (not connected: the default device plays until it is; Windows' name of the device is what counts, so a device that comes back under another name must be chosen again) |
| `[audio]` | `latency_ms` | 20 .. 250 (50) | how far ahead the sound is prepared, in ms (less = sooner, more = fewer gaps) |
| `[controls]` | `older_gamepads` | 0 / 1 (0) | SDL's DirectInput detection, for older gamepads (docs/INPUT_AND_SAVES.md "Older gamepads") |
| `[hotkeys]` | `menu` | an SDL key name, or `none` (`F1`) | opens the in-game menu |
| `[hotkeys]` | `fullscreen` | an SDL key name, or `none` (`F11`) | switches between the window and fullscreen |
| `[hotkeys]` | `problem_report` | an SDL key name, or `none` (`F12`) | saves a problem report, in a run started with `--problem-reports` (docs/DIAGNOSTICS.md) |
| `[hotkeys]` | `fps_counter` | an SDL key name, or `none` (`F10`) | shows or hides the frame-rate counter |
| `[hotkeys]` | `menu_gamepad` | `back+start`, `guide`, `none` (`back+start`) | a gamepad's way to open the in-game menu |
| `[diagnostics]` | `name_other_programs` | 0 / 1 (0; 1 before 1.0.1, and an older file's 1 is read as 0) | the stall lines of the session log name the 5 other programs that used the most CPU (docs/DIAGNOSTICS.md "Stalls") |

### Command line

`--launcher` (show it even when switched off), `--no-launcher` (start at once; without game data the program then
asks for the disc with a file dialog as before), `--disc FILE`, `--data FOLDER`, `--scale N` (internal resolution),
`--fullscreen`, `--renderer vulkan|opengl` (the graphics API, above), `--aspect A` / `--hud-position centered|edges` (scripts: `--hud-spread N`, 0..100;
docs/WIDESCREEN.md), `--frame-rate` / `--frame-limit` (docs/FRAMERATE.md), `--edge-smoothing` / `--post-smoothing`
(anti-aliasing, above; also in headless and scripted runs) and the 0.4.0 options `--scaling smooth|area|sharp`,
`--sharpening N` (0..100), `--brightness N` (-50..50), `--texture-filter game|bilinear|nearest`, `--texture-sharpness
N` (-8..8), `--anisotropic game|1x|2x|4x|8x|16x`, `--shadow-quality normal|high|very_high` and `--console-colour
off|on` (also headless and scripted) win over the settings for that run and
are not saved into `settings.ini` (an `--aspect` never switches the game's own Wide Screen option on: only choosing
a wider aspect in the launcher or the in-game menu does): the launcher and the
in-game menu show the values the run uses, and a value you change there replaces the option (it is saved, applies for
the rest of the run, and Restart now leaves the option out). `--save FOLDER` chooses the save folder and with it the
settings files. `--import-save F` (repeatable; experimental) imports the GameCube / Dolphin save F onto the memory
card in Slot A and starts no game: it asks with message boxes, so it refuses `--headless` (exit code 2); exit code 0
every file imported, 1 some refused, 3 nothing imported
([INPUT_AND_SAVES.md](INPUT_AND_SAVES.md#importing-gamecube--dolphin-saves-experimental)). `--problem-reports` (1.0.1)
turns problem reports on for that run: the problem report key (F12) saves one, and the last moments (pictures, sound,
input) are kept in memory for it and for crash and hang reports; without it the key does nothing (docs/DIAGNOSTICS.md
"Problem reports"); `--input-history-minutes N` lengthens the input such a report keeps. Development only: `--lod-costs
zero|measured` (`zero`, the default, stores 0 as every machine's draw time; `measured` measures
it on the PC as 0.3.0 did; above, "The machines' detail in races").

`--console` (development): the program's messages in a text window. `ProjectZero.exe` is a window program (no text
window opens with it; its messages go to the session log once it is open, docs/DIAGNOSTICS.md "Session log" -
not those of `--help`, a wrong option, `--restore-saves` or `--import-save`, which end before it; the restores
are also written to `save\backups\recovery.log`): cmd and PowerShell do not wait for it and show none of its output
unless asked. In cmd use
`start /wait ProjectZero.exe --console` (the messages in cmd's window; Ctrl+C or closing that window ends the game as
closing its window does). From Explorer, a shortcut or the Run dialog `--console` opens a text window of its own
(closing it ends the game normally, within about 4 s). In Windows PowerShell pipe it
(`.\ProjectZero.exe --console ... | Out-Host; $LASTEXITCODE`: it waits, shows the output and sets the exit code)
or use `$p = Start-Process -Wait -NoNewWindow -PassThru ProjectZero.exe -ArgumentList ...; $p.ExitCode`
(Start-Process alone waits but never sets `$LASTEXITCODE`); a plain `& .\ProjectZero.exe` returns at once and
leaves `$LASTEXITCODE` as it was (tried with Windows PowerShell 5.1 and a window program).
Git Bash, ctest, `cmake -P`, Python and .bat files wait for it and get its output and exit code as before; with their
pipes or files `--console` changes nothing. `--help` (also `-h`) lists every option, also the ones for development and
tests (from a command prompt also without `--console`: it prints into that prompt's window; started from Explorer
nobody sees it). A wrong option ends the program with exit code 2; its message (and, for an unknown option, the
list) prints the same way: into the pipe or file the output goes to, else into the command prompt's window, and
started from Explorer nowhere (nothing opens). Neither `--help` nor a wrong option writes a session log (the options
are read before it opens).

## For developers

### Design choices

- The UI is **Dear ImGui 1.93.0**, vendored unchanged in `third_party/imgui` (core, `imgui_impl_sdl3`,
  `imgui_impl_vulkan`, `imgui_impl_opengl3`), drawn in the game's own window by the active
  graphics backend: launcher and in-game menu are the same UI everywhere. Font: ImGui's own scalable default font
  (`AddFontDefaultVector`, no font files). No `imgui.ini`.
- The launcher shows at every start unless the command line has `--no-launcher` or the player switched "show at start"
  off (`--launcher` forces it). Headless and scripted runs (`--headless`, `--input`, `--frames`) never show it.
- The in-game menu opens with F1 (configurable) and a gamepad combination: by default **hold Back (View / Select /
  Share / Minus) and press Start**; alternatives in the Hotkeys page: the Guide button, none. The game is paused while
  it is open (below, "The in-game menu's pause").
- Restart now restarts the whole program (a new process with this run's command line, without the options whose
  settings the player changed, plus `--no-launcher` when the game data is there): the graphics backend and the data
  folder are chosen once at start-up, and a clean start is simpler and safer than tearing down the renderer and the
  game under a running game.
- Settings files: **`settings.ini` is new; `input.ini` and `memcard.ini` are kept** as they are. The platform layer
  reads them itself (PADInit, CARDInit), their tests and the problem reports use them, and players' existing files keep
  working; merging them would gain nothing but a migration. The launcher edits all three (`pad::save_settings`,
  `card::save_slot_settings`).
- Windows x64, Linux x86-64 and macOS on Apple Silicon; the code stays portable where that
  costs nothing: SDL3 for window, dialogs, processes and URLs; OpenGL 4.1 core is the fallback for older drivers
  (docs/RENDERER.md "OpenGL backend").
- The graphics API: Vulkan stays the default; the choice applies at the next start (`Apply::Restart`);
  `--renderer` wins over the setting and never falls back; when the chosen API cannot start, the other one runs for
  this run only and the settings keep the player's choice. Why keep it: an API can fail once (a driver being updated,
  a remote desktop session, an external GPU unplugged), and silently switching would leave the player on the other
  API for good without knowing; but asking at every start would nag, so the message box offers to make the other
  API the choice, and the launcher shows the notice under its title instead of a box.
- In the launcher, Start game after a change of the graphics API switches to it at
  once (window and renderer made again, the code of the start-up fallback: `open_graphics`), instead of at the next
  start; the in-game menu keeps "takes effect after a restart" + Restart now (the game runs then: its textures, EFB
  copies and display lists live in the renderer). Headless and scripted runs never fall back to the other API (a
  test that passed on OpenGL after Vulkan failed would hide the failure); they stop with "<API> could not start:
  <reason>" and exit code 1. Only a player at the screen gets the fallback.
- The frame-rate counter (to see how the game performs at different stages and resolutions): content "FPS +
  details" (the big number = presents to the window a second; a second line with the game's frames a second, the work
  per game frame in ms, the internal resolution and the API) with a setting for "FPS only"; the corner of the window
  (not of the letterboxed picture) as a setting, top right by default; off by default; an on / off hotkey, F10 by
  default, on the Hotkeys page, its toggle saved like a live setting; the launcher's and the in-game menu's Graphics
  page have the switch, the detail and the corner, applied at once. Choices made in the implementation:
  the counter stays over the in-game menu with the numbers of the pause ("paused"), so a change of its settings shows
  at once; the detail and the corner can be chosen while it is off (F10 shows it later); scripted and headless runs
  never show it.

### Code

| file | what |
|---|---|
| `src/app/settings.h/.cpp` | the model: `Settings` (every setting with its default), the field table (`fields()`: section, key, kind, range or names, live / restart, the comment written into the file), `validate`, `to_text` / `from_text` (file format, keys of a newer program kept in `Settings::extra`, `migrate` for older versions), `load` / `save` (crash-safe, `storage::write_atomic`), `restart_needed` |
| `src/app/ui/ui.h/.cpp` | the ImGui context: style, scale (a 720-pixel-high window = 1, the display's scale when more, never so large that the 900x560 design does not fit), events (`imgui_impl_sdl3`), frames (`begin_frame` / `end_frame` hand the draw data to the renderer), headless input for the dumps, `tag()` names widgets for scripts |
| `src/app/ui/settings_ui.h/.cpp` | the settings screen (`SettingsUi`): pages, the extraction thread, file dialogs (SDL; their callbacks may come from another thread), the restore walk and the save import as child processes (`ProjectZero --restore-saves`, `ProjectZero --import-save F ...`, SDL_CreateProcess), `apply_window` |
| `src/app/ui/controls_page.cpp` | the Controls page: gamepads (opened by the page itself, keys as `pad.cpp` makes them), port assignment preview (`pad::assign_ports`), capture, the live view (`pad::map_input` over the page's own key state and the port's gamepad) |
| `src/app/ui/launcher.h/.cpp` | the launcher's loop in the window (events, frames, `render::present(true)` = black picture with the UI), the development dumps and `UiScript` (the dumps' script commands, also used by the in-game menu's development scripts) |
| `src/app/ui/fps_counter.h/.cpp` | the frame-rate counter (below, "The frame-rate counter's code") |
| `src/app/ui/game_menu.h/.cpp` | the in-game menu: its keys in the game's event pump (`game_menu_event`: F1, the gamepad combination, F11, F10, window size changes), the menu's loop (`game_menu_poll`, called at the end of every event pump: the game waits there), the pause, applying and saving at closing, Restart now (an `atexit` handler registered first in `main`, so it runs after the saves were flushed and the memory card session ended) |
| `settings_ui.h` `apply_live` | every live setting's applier, shared by the launcher and the in-game menu: the window, `render::set_vsync` / `set_internal_scale` / `set_presentation`, `audio::set_volume` / `set_output_device` / `set_output_latency_ms`, the ultrawide option (`apply_aspect`: `vi::set_target_aspect`, `vi::set_hud_spread`, `vi::request_wide_screen` when the aspect ratio becomes wider than 16:9 or is chosen so; "auto" follows the window's size), the frame rate (`set_frame_rate_hook`: main.cpp installs `pacer::apply_settings`), `diag::set_report_key` |
| `src/render/render.h` "UI overlay", `backend.h` | the backend-neutral hook: `overlay_init`, `overlay_new_frame`, `set_overlay(ImDrawData*)` (drawn once by the next present into the window, after the game picture and the diagnostics square: never in frame dumps, readbacks or thumbnails), `render_overlay_rgba` (development), `overlay_shutdown`; `set_presentation(stretch, linear)` |
| `src/render/vulkan/vk_overlay.cpp` | the Vulkan side: `imgui_impl_vulkan` through volk with dynamic rendering into the swapchain image (views made with the swapchain), format = the swapchain's (pipeline re-made if it changes), `ImageCount` = frames in flight + 1 |
| `src/app/main.cpp` | start-up: windowed runs load the settings (`load_player_settings`: file + command line), create the window hidden, `apply_window`, show it, start the renderer, run the launcher, then extract if needed and start the game with the chosen picture and sound settings; headless runs start exactly as before. The graphics API: `GraphicsApi` (the choice, `--renderer`, `player` = may fall back, the fallback and its texts), `create_window` (`SDL_WINDOW_VULKAN` or `SDL_WINDOW_OPENGL`, at a `WindowPlace` when it replaces a window), `start_renderer` (with the reason of a failure), `open_graphics` (window + renderer of one API, nothing left behind on a failure), `start_graphics` (the start: the chosen API, the other one for a player, else "<API> could not start: <reason>"), `switch_graphics` (the launcher's Start game on another API; back to the old one when the new one fails), `run_launcher` (the launcher again with the notice after a failed switch); `fallback_message` (the message box); `diag::set_graphics_api` (the log's header, reports; the launcher's Quit before the header prints `log_graphics_api`'s line instead) |

The OpenGL backend implements the same `Backend` overlay functions with `imgui_impl_opengl3` (src/render/gl,
docs/RENDERER.md "OpenGL backend"); `ui::init` initialises the SDL3 platform side for the API in use:
`ImGui_ImplSDL3_InitForOpenGL(window, SDL_GL_GetCurrentContext())` when `render::backend_name()` is "OpenGL", else
`ImGui_ImplSDL3_InitForVulkan` as before (in ImGui 1.93.0 both, and `InitForOther`, only set up events, mouse and
gamepads; the GL context is not used). The UI's renderer side stays in the render backend's overlay hooks.

Other port changes for the settings: `audio::set_output_device` (also while the game runs: the output stream moves to
the new sound card, the prepared sound stays in the ring), `check_output_device` (0.9.1: at the end of every event pump
of the game thread, a chosen sound card that was unplugged or plugged in again; docs/AUDIO.md "The sound card"),
`output_route` / `output_route_text` (where the stream plays: what the Audio page and the session log say),
`set_output_latency_ms` (live), `set_volume` (SDL stream gain: only what the sound card plays; `--audio-out` and problem
reports keep the game's level), `output_devices`; `card::SlotSettings` with `load_slot_settings` / `save_slot_settings`
(memcard.ini); `extract.h` `ExtractOptions::progress` and `identify_disc`; `diag::set_report_key`.

### The frame-rate counter's code

- `src/app/ui/fps_counter.cpp`: set up once in `main.cpp` after the in-game menu (`fps_counter_setup(window,
  allowed, settings)`; allowed = a window and not scripted, or `FZGX_FPS_TEST=1`), changed by `apply_live`
  (`fps_counter_apply`), the hotkey (`game_menu_event`, and in the menu's own loop) and the menu's pause
  (`fps_counter_pause`). While it is on in an allowed run, the frame pacer calls its present hook
  (`pacer::set_present_hook`, `frame_pacer.h`): at every game frame (the VI's present or, unlocked, its commit) and
  right before every present to the window (the VI's, the pacer's interpolated and latest pictures). The hook counts,
  takes the averages every half second at a game frame (presents / s, game frames / s, (wall time - `port::idle_ns`
  time) / game frames: the same measure as `--perf`'s "cpu" column), and hands its ImGui draw data to the renderer
  (`render::set_overlay`; the backends draw it into the window after the picture, `render.h` "UI overlay").
- Its ImGui frame (`ui::begin_overlay_frame` / `end_overlay_frame`: no platform backend, so no events, mouse, keys or
  gamepads are read; no ImGui window, only text and a box in the foreground draw list) is made again only when the
  numbers changed, the window's pixel size changed or another UI frame (the in-game menu) replaced ImGui's draw data
  (`ImGui::GetFrameCount()`); every other present hands the same draw data again. The glyphs of every character it can
  show are made at once for each size (one texture upload). The ImGui context is the in-game menu's
  (`ui::init`, made when the counter is first switched on, or by the menu).
- Off (the default), nothing runs: the pacer's hook is null (one test per present), no ImGui context is made for it,
  no clock is read; with default settings every picture, sound and timing is as before (vk_guard compare).
- In the in-game menu (`run_window`) `fps_counter_draw_paused()` draws it into the menu's own UI frame.
- The problem report's square (`report::indicator()`, drawn by the backends at present: `vk_device.cpp` /
  `gl_present.cpp`, s = max(8, picture height / 24) pixels, s from the picture's top and right edges): `poll_indicator`
  at each present / paused draw notices it come and go (and the picture's aspect, `render::last_frame_aspect`) and makes
  the counter's frame again; `indicator_rect` computes it in UI units as the backends place it, and a box closer than
  4 (scaled) units to it moves below it (above it in a bottom corner). `!fps-check` prints the square too
  (`tests/app/fps_counter.txt` asks for a report at frame 241 and checks the box is clear of it).
- The problem report's `state.txt` gets `fps_counter_report_line()` (problem_report.cpp).
- Cost (2026-11-02; in-run A/B: F10 pressed every 100 frames during the Split Oval time attack race, unlocked frame
  rate, 1920x1080 hidden window, a 59.97 Hz display, real time; per present to the window, the frame pacer's
  `--perf-csv` cost column): Vulkan +0.04 ms (mean 0.553 -> 0.595, median 0.489 -> 0.527; measured again later: mean
  +0.008, median +0.016). OpenGL first +1.5 ms (mean 2.09 -> 3.57, median 1.63 -> 3.55; the same without the presenter
  thread, `FZGX_GL_NO_PRESENTER=1`): a wait, not work - `ImGui_ImplOpenGL3_RenderDrawData` (third_party) read ~25
  pieces of GL state with `glGetIntegerv` / `glIsEnabled` and made and deleted a vertex array object at every call, and
  on the test PC's driver either one makes the driver's own thread finish everything queued before it (the race's picture: ~1.6 ms,
  measured with a `glFinish` in front; in a scratch copy the call took 0.6 ms as it was, the same without the state
  reads, the same with one kept vertex array, 0.006 ms with neither). Fixed the same day in the OpenGL backend:
  `gl_overlay.cpp` draws ImGui's draw data with its own small renderer (docs/RENDERER.md "OpenGL backend", *UI
  overlay*; no state reads, one vertex array and buffer pair per context). With it (same method, alone on the machine,
  on - off per present): OpenGL mean +0.015 / median -0.005 ms (a first run: mean +0.24, median +0.04 - with vertical
  sync the present's time is mostly the wait for the display, and a run that happens to sit at another phase of it
  moves the mean), plain 4.1 path (`FZGX_GL_PLAIN41=1`) +0.014 / +0.026 ms; with vertical sync off (settings.ini
  `vsync = 0`, so the present waits for nothing) OpenGL -0.08 / -0.01 ms and plain 4.1 -0.10 / +0.01 ms, against
  +1.52 / +1.94 ms with ImGui's renderer (`FZGX_GL_IMGUI_DRAW=1`) in the same session. The overlay draw itself
  (`FZGX_GL_UI_TIMING=1`, CPU time): 0.003 ms against 1.4-1.6 ms. The launcher and the in-game menu got faster on
  OpenGL too (they paid the same wait; RENDERER.md "Speed").

### Adding a setting

1. A member in `settings::Settings` with its default, and a row in `make_fields()` (section, key, kind, range or names,
   `Apply::Live` or `Apply::Restart`, one line of help). Load, save, validation and the file's comments follow.
2. A widget on its page (`settings_ui.cpp`); call `live_changed(before)` when it applies at once, and
   `restart_note(section, key)` after a widget of a restart setting (in the in-game menu it says "takes effect after a
   restart").
3. Apply it: at start in `main.cpp` (after the launcher), live in `apply_live` (`settings_ui.cpp`; the launcher and
   the in-game menu call it at every change).
4. A line in the tables above and in `tests/app/test_settings.cpp` if it has a new kind of value.

The ultrawide and frame-rate settings: `[graphics] aspect_ratio` (text: game, auto, 21:9, 32:9, W:H or a number;
`settings::aspect_value` / `target_aspect` read it, also for `--aspect`; choosing one wider than 16:9 in the launcher
or the in-game menu switches the game's own Wide Screen option on, and races are widened only in that mode:
docs/WIDESCREEN.md "The game's Wide Screen option"), `hud_position` (centered / edges, version 2
of the file; version 1's `hud_spread` 0..100 % is migrated: 0 -> centered, else edges), `frame_rate`
(fixed60 / unlocked) and `frame_rate_limit` (30..1000, 0 = the display's refresh rate).

`[graphics] wide_screen_request` (none / pending; since 0.2.1) is the program's own note, not a
choice, and no page shows it: `pending` = an aspect ratio wider than 16:9 was chosen (in the launcher or the in-game
menu; also `auto`, which asks when the window becomes wider) and the game has not saved its own Wide Screen option on
yet - a new memory card saves its game data in Normal before the game takes the request, so without the note a choice
made at the first start was lost at the next one. A player's start with it pending asks the game again, and `auto`
chosen on a window not wider than 16:9 stays armed across starts the same way. It
is cleared when game data with Wide Screen on is loaded from the card (the game's ordinary saves do not change the
game data's save time, so a save of Wide Screen ends it at the next start's load) or a new game file is made with it,
when the player leaves the game's OPTIONS > Screen Mode with Normal (4:3) set there (the game's own setting wins; this
also cancels an armed `auto`), or when an aspect ratio not wider than 16:9 is chosen. A memory card load is no
choice of the player: game data in Normal loaded from the same card or another one keeps the request
(ui/settings_ui.h `wide_screen_request_setup` / `_frame`, settings.h `WideScreenWatch`, docs/WIDESCREEN.md "The
game's Wide Screen option").
`settings::save` keeps the file's value of this key (the launcher and the in-game menu write their copies of the
settings, which may be older), only `settings::save_wide_screen_request` changes it; headless and scripted runs never
read or write it.

### The in-game menu's pause

The window's events are pumped by the VI layer at every `VIWaitForRetrace` (the game's frame loop), on the game
context that holds the baton. The pump ends with `game_menu_poll()`: when F1 or the combination was seen, the menu's
loop runs right there, so the game is held at a safe point at the end of its frame - no game thread runs (they need the
baton), no interrupt, retrace, alarm or sound service runs (they run at safe points only), DVD reads that finish are
queued as events. Around the loop:

- `port::set_clock_paused` (os.cpp): `now()` stands still in real time (the paused time is left out afterwards), so
  the retrace timing, alarms, the movie player's clock and the AX mixer see no time pass; virtual time only moves
  when the game waits, so it does not move at all.
- `audio::set_paused`: the sound card's stream stops taking sound (`SDL_PauseAudioStreamDevice`); what was prepared
  plays on at the resume, the "heard" estimate of the movies goes on from where it stopped. A sound card unplugged or
  plugged in while the menu is open moves the stream too (the menu's event pump checks it, 0.9.1); the new stream
  stays paused until the menu closes.
- `pad::set_paused`: the motors stop (the game's motor command runs again at the resume); at the menu's resume every
  host button held then reads as released until it is let go (one of them closed the menu; injected input of scripts
  is never changed). When the menu ends the program (Quit, Restart now) the sound stream stays paused: what was
  prepared before the menu opened is not heard after the player quit.
- The frame pacer (docs/FRAMERATE.md) is suspended (`game_menu_set_pause_hook(pacer::suspend)`), the hang watchdog
  does not count (`crash::wait_begin`). Since 0.9.1 the whole visit, the first start of the menu's UI included, is
  one deliberate wait (`crash::Wait` in `run_menu`): the session log's stall, slow-frame and frame-rate lines leave
  its time out (`crash::deliberate_wait_ns`, docs/DIAGNOSTICS.md "Stalls").
- The menu presents with `render::present_paused()`: the picture of the last present again (not a display copy made
  since), with the UI overlay over it; frame dumps, readbacks, thumbnails and statistics do not change. A new internal
  resolution is made by the renderer between frames as always (`set_internal_scale`).

At closing the menu applies what is left, saves the three files, writes one session-log line for every setting this
visit changed (0.9.1, `SettingsUi::log_changes`: `menu: setting changed: ...`, docs/DIAGNOSTICS.md), the controller
layer reads input.ini again (`pad::reload_settings`), changed memory card slots are swapped like a card pulled out
(`card::set_slot_folder`), the backup count is set (`backup::set_count`). Headless and scripted runs (`--headless`,
`--input`, `--frames`) never open the menu by a key, so the menu changes nothing in any test or state-log check
(docs/TESTING.md).

The setting "When the game window is not in front" = Pause uses the same pause: after the menu, `game_menu_poll` checks
the window (SDL's flags: no keyboard focus or minimized; only a player's window that is shown,
`GameMenuSetup::focus_pause`, `settings.h` `not_in_front_pause_off`) and waits in `run_not_in_front`
(`ui/game_menu.cpp`) with `pause(true)` (the clock, the sound stream, the rumble and the frame pacer as above, the hang
watchdog told it is a deliberate wait, the stall marker "game window not in front (the game is paused)"). Its resume
does not treat held buttons as released (nothing the player pressed ended this pause: a gamepad button held through it
goes on; SDL itself lets go of the keyboard's keys when the window loses the focus), and a quit while it waits leaves
the sound stream paused. The stall catcher (docs/DIAGNOSTICS.md "Stalls") leaves out every gap between two pictures in
which a deliberate wait ended (`crash::deliberate_waits_ended`), also one too short for its first look. It reads the
window's events one at a time (the session log's window lines, quit, a new size or display), presents the paused picture
with its notice only when the window shows more of itself (exposed, resized, restored), and returns as soon as SDL says
the window is in front. The event that woke the wait (normally the focus event) is read and logged there; the events
after it stay queued for the game's event pump. The session log says "focus: the game window is not in front: the game
is paused (retrace R)" and "focus: the game window is in front again: the game goes on (retrace R, paused T ms)" (R the
same number: the game did not run), or "focus: the program is asked to quit while the game is paused (after T ms)"; Keep
running prints nothing new (the log already has "window: focus lost / focus gained / minimized / restored"). While the
in-game menu is open the game is paused anyway and the menu stays open when the window loses the focus. Headless runs,
scripted runs (`--input`, `--frames`) and windows nobody sees (`FZGX_HIDDEN_WINDOW`, the launcher's test mode) never
pause; with Pause in settings.ini such a run says once "focus: the setting Pause (when the game window is not in front)
does not apply to this run: headless (no window)" (or "a scripted run", "a window nobody sees": the first that applies,
in this order). Development: `FZGX_FOCUS_TEST=MS` lets Pause apply to a window nobody sees or a scripted run's (such a
window never has the focus: with Pause set the game pauses for real at its next event pump) and asks the program to quit
MS ms after such a pause began (SDL's quit event, as closing the window): the test of the real pause and of quitting
while it waits.

### Development commands of input scripts (src/app/input_script.h; main.cpp `settings_dev_command`)

- `!menu=FILE`: the in-game menu opens at the game's next frame (headless too) and runs the UI script FILE (relative
  to the input script's folder): the launcher dumps' commands (`page`, `click NAME`, `key`, `hold` / `release`, `text`,
  `dump NAME` into the run's `--dump` folder, `save`, `expect-file`, `expect-capturing`, ...) plus `close`; the menu
  closes at `close`, at a Back to the game click or at the script's end. "menu: open (the game is paused)" and "menu:
  closed (back to the game)" mark it in the output.
- `!menu`: opens the menu as F1 does (a window only); `FZGX_MENU_TEST=close:N` presses Back to the game after N menu
  frames, `restart:N` Restart now (the restarted program gets `close:N`).
- `!host=N`: controller N reads the host's devices again (the keyboard as input.ini maps it) until a script line for it.
- `!not-in-front=N` (N 1..100000; headless too): the window counts as not in front for N checks (a test never sees a
  real window's focus). With Pause the game waits N checks at its next event pump (headless: 10 ms each; with a window:
  until its next event or 10 ms): "focus: the game window is not in front (simulated): the game is paused (retrace R)"
  / "focus: the game window is in front again (simulated): the game goes on (retrace R, paused T ms, N checks)". With
  Keep running the game runs on for N event pumps: "focus: the game window is not in front (simulated): the game keeps
  running (retrace R)" / "focus: the game window is in front again (simulated; the game ran on: retrace R2)".
- `!audio-device=gone` / `!audio-device=back` (0.9.1; a run with a sound card stream, elsewhere nothing happens): no
  playback device counts as connected, as if the chosen sound card had been unplugged / SDL's list of the devices
  counts again (`audio_port.h` `detail::set_output_devices_for_test`); the sound follows at the next event pump of
  the game thread and the session log says where it plays. With `SDL_AUDIO_DRIVER=dummy` (SDL's silent driver, one
  playback device "System audio playback device") no real sound card is used (ctest `app_audio_device_follow`).
- `!keys=K1,K2` (SDL key names, `none`): a test keyboard with these keys held replaces the real one, also headless.
- `!pad[=LABEL]`: prints the buttons the game read at its last PADRead: `pad LABEL: 1[A START] 2[-] 3[off] 4[off]`.
- `!fps-key`: presses the frame-rate counter's hotkey the way the system delivers it (Windows: `WM_SYSKEYDOWN` /
  `WM_SYSKEYUP` posted to the window for F10 - Windows sends F10, the key of a window's menu bar, as a system key; SDL
  turns it into a normal key event: two presses in a row both arrive -, `WM_KEYDOWN` / `WM_KEYUP` for other F keys;
  elsewhere SDL key events). `!fps-check=LABEL`: prints where the counter is ("fps counter: check LABEL: shown in the
  top-right corner of the window 1280x720 (box ...; text pixels ...): "60 fps" | "game 60 · ..."", or "hidden") and
  writes its overlay alone (`render::render_overlay_rgba`) as `fps_counter_LABEL.png` into the `--dump` folder (else
  the save folder). A scripted run shows the counter only with `FZGX_FPS_TEST=1` (then its hotkey's toggle is also
  saved into settings.ini, as in a player's run).
- `!edge-smoothing=MODE` (off, msaa2 .. ssaa8) and `!post-smoothing=MODE` (off, fxaa, smaa): switch the anti-aliasing
  as the in-game menu does (the renderer only; settings.ini stays). `!expect-edge=MODE` / `!expect-post=MODE`: what the
  renderer runs (`render::edge_samples` and `edge_sample_shading`; `render::post_smoothing_in_use`: off when the mode
  set cannot run) must be MODE, else the run goes on to its end and exits with code 1 (the reason on standard error;
  ctest app_aa_fallbacks checks that `!expect-post=smaa` fails while SMAA cannot run); a switch takes effect between
  frames or after the next display copy, so check a few frames after it. Both print "edge smoothing in use: MODE" /
  "post-process smoothing in use: MODE"; without `=MODE` they only print it (run_scenario.cmake `-DEDGE` expects the
  line with the mode of `--edge-smoothing`). Used by `tests/scenarios/edge_race.txt` and `edge_switch.txt`.
- UI scripts' `click NAME` on a widget of the page that is outside the page's visible part (a small window, a big UI
  scale) scrolls the page to it first (`SettingsUi::scroll_page`, the frame's "page.view" tag). `mouse-down NAME` /
  `mouse-up` (0.4.0): the mouse button pressed on a widget's middle and held there (a slider dragged) until
  `mouse-up`; the commands in between (a `dump`) see it held.
- The other graphics options (0.4.0): `!scaling=MODE`, `!sharpening=N`, `!texture-filter=MODE`,
  `!texture-sharpness=N`, `!anisotropic=MODE`, `!shadow-quality=Q`, `!brightness=N`, `!console-colour=MODE` (the
  values of their command-line switches) switch them as the in-game menu does (the renderer only; settings.ini stays)
  and print "NAME: VALUE". `!expect-texture-filter[=MODE]`, `!expect-anisotropic[=MODE]` (`game` while the game's own
  is in use, else the forced count as the graphics card limits it: 16x forced on plain OpenGL 4.1 runs `1x`),
  `!expect-shadow[=Q]` (also prints "shadows drawn again: N") and `!expect-console-colour[=MODE]` print what the
  renderer runs ("texture filter in use: nearest", ...) and fail the run at its end (exit code 1) when it is not MODE.
  `!window-dump=NAME` writes the picture as the window shows it now (render.h `read_window_rgba`: the window's options
  applied, no UI; a 1280 x 960 window when headless) as `window_NAME.png` into the `--dump` folder (else the save
  folder). `!expect-lod-costs` (after a race has started): the machines' stored draw times must all be 0, or with
  `--lod-costs measured` some must not be ("lod costs (zero): 0 not 0, largest 0 us"). A run that drew shadows again
  prints "shadows drawn again: N" at its end, on a line of its own (the renderer's statistics line stays as it was).
- The game-state commands of the unlock checks are listed in docs/STATUS.md "Unlock conditions" (`!unlocks`,
  `!cup-cleared=CLASS-CUP`, `!part-available=N`, `!unlock-master-class`, `!rivals-weak=N`, ...). 0.7.0 adds two for the
  Grand Prix checks (src/app/dev_commands.c): `!ax-course=N` buys AX course N (0 Sonic Oval, 1 Screw Drive .. 5
  Spiral) as the shop does; with courses 1-5 bought the Grand Prix offers the AX cup, without `!unlock-all` (which
  puts every part on sale and hides a cup's part reward). `!results[=LABEL]` prints the cup results as game.c keeps
  them: a header `results LABEL: kind K cup C race R of 5 class L racers N players P | race order ... | total order
  ...` (the racers by their place in the race, by which equal totals are ordered, and the last total ranking the game
  computed), then per racer `results LABEL racer I: P1|COM machine M "NAME" | placings A B C D E | race points A B C D E
  | points T | total place K` (placings 1..30, `DQ` disqualified, `-` running or not run). After a cup (the ceremony,
  the notices, the mode select) these are the values the rewards were ranked by; tests/scenarios/check_rewards.py
  checks them and the rewards against the rules.
- 0.8.0 (story mode, the staff ghosts and the pilot points; src/app/dev_commands.c): `!story-cleared=DIFFICULTY-CHAPTER`
  marks story chapter CHAPTER (1..9; 0 the prologue) cleared on DIFFICULTY (0 Normal, 1 Hard, 2 Very Hard) as a first
  clear does, without that clear's rewards (for rules that look at the other chapters, such as Magic Seagull after
  every chapter on Hard). `!staff-ghost=COURSE` puts the staff ghost of COURSE on sale in the shop as a time attack
  within 10 s of the staff time does, without its notice and 10 tickets (COURSE: a course id of the five cups: Ruby 1
  16 26 8 5, Sapphire 14 7 11 13 3, Emerald 15 10 29 9 27, Diamond 24 25 17 21 28, AX 31 32 33 34 35 36; another
  number is refused when the script loads). `!rivals-weak=N` now also acts in the races of the story mode.
  `!ghosts[=LABEL]` prints the current race's ghosts: `ghosts LABEL: count N visible V plates STAFF G1 .. | result R |
  staff result S | course C staff FF time M'SS"mmm` (the ghosts raced against and their name plates, `STAFF` for the
  staff ghost; the race against them as the game judges it at the goal, 1 faster than all of them, 3 not, `-` without
  ghosts; 1 when the last race beat the staff ghost; the race's course, its staff ghost's flags - 01 on sale, 02
  seen, 04 bought, 08 beaten - and staff time, `staff - time -` without one); the story ghost's file is named by the
  game's own line `StoryGhost : story_ghost/ghostNN.bin N` when a story race loads it. `!results` also prints the pilot
  points since 0.8.0: the header ends with `| pilot bonus B` and each racer line with `| destroyed A B C D E | pilot
  points P0 .. P5 | win W target T speed S specials X` (the machines destroyed per race and the pilot points of the
  last race the game computed them for, game.c game_calc_pilot_points; check_rewards.py pilot-points checks the
  placing and destroy points against the original's tables).
- 0.8.0 (the interviews): `!interviews[=LABEL]` prints the questions each pilot was asked in the winners' interviews,
  as the game keeps them in the progress: `interviews LABEL: W0 W1 .. W40`, the words of pilots 0..40 in hexadecimal,
  bit Q - 1 set when the champion was asked question Q (interview.c: A at the question menu; spline.c
  progress_set_interview_flag). The interview sweep (tests/scenarios/sweep/gp_ending_*.txt) checks the question it
  asks with it.
- 0.8.0 (recorded drives): `!balance=N` sets controller 1's balance slider of the machine settings
  (`RaceSetup.slider[0]`: player 1's when controller 1 plays; a drive on another controller needs its own template)
  (0..100, 50 the middle, as a new game data has it; another number is refused when the script loads, with the
  message of an unknown command) as the menus would leave it, so a test made from a recorded drive
  (tools/scenario/report_drive.py, its template's `#@balance F` line) plays with the slider the player had. Run it
  after the boot's game data step (the memory card load or a new game data: the saved sliders replace an earlier
  value; measured: `10 !balance=45` gave `P1 50`) and before the menus leave the machine settings. The menus also set
  a port's slider back to 50 when its machine is not on the machine map, and in the AX and first-configuration flows;
  a value they replaced shows only as the test's failing balance slider expect line. The value is saved with the
  game data like the menu's slider. The session log names the sliders at every countdown
  (`race: balance slider: P1 50`, docs/DIAGNOSTICS.md). An input script line's `trig L R` (0..255) sets the analog L
  and R triggers' travel (src/app/input_script.h; a problem report's input.txt keeps a gamepad's half-pressed triggers
  so; a pulsed `L:ON/PERIOD` / `R:ON/PERIOD` still presses its trigger fully on its on frames).

### Tests (no window is shown, no sound is played)

- `app_settings` (`tests/app/test_settings.cpp`): defaults, text round trips of every kind of field, validation and
  warnings, keys of a newer version kept, older versions migrated (version 1's `hud_spread` -> `hud_position`), `restart_needed`, the files (UTF-8 paths), and
  memcard.ini through `card::load_slot_settings` / `save_slot_settings`.
- `app_launcher_pages`: `ProjectZero --ui-dump DIR --save S` draws every page headless (the renderer's `render_overlay_rgba`)
  into `DIR/launcher_<page>.png`; look at them with any image viewer.
- `app_launcher_script`: `ProjectZero --ui-dump DIR --ui-script tests/app/launcher_script.txt` drives the launcher with
  synthetic clicks and keys (commands in `src/app/ui/launcher.h`: `page`, `click NAME` on widgets named with
  `ui::tag`, `key`, `hold` / `release`, `text`, `dump`, `save`, `wait-idle`, `expect-file`, `expect-capturing`,
  `expect-ready`): remaps keys by capture (Escape cancels, Delete clears), checks the test view, a hotkey, and the
  three files written.
- `app_launcher_window`: `FZGX_LAUNCHER_TEST=quit:30 ProjectZero --save S --data <none> --null-audio`: the real launcher in a
  window that is never shown (Vulkan swapchain, `imgui_impl_sdl3`, the overlay in the present), quits after 30 frames;
  the three files must be written and `settings.ini` must not take over `--data`; the output says how long the
  graphics took to start (0.9.1: `graphics: Vulkan started in N ms (the window N ms, the renderer N ms)`).
- `app_launcher_start` (needs `FZGX_DATA`): `FZGX_LAUNCHER_TEST=start:30` and 240 frames of the game after it.
- `app_ingame_menu` (needs `FZGX_DATA` and Python, `tests/app/check_ingame_menu.cmake`): `tests/app/ingame_menu_race.txt`
  (a time attack race) three times headless: as it is; with `!menu=menu_scale.txt` at race frame ~260 (every page
  drawn over the paused race, internal resolution 2x -> 3x, closed): the state of every race frame
  (`tools/test/state_log.py compare`) and the sound (byte for byte) must equal the first run's, the last picture must
  be 1.5 times as big; with `!menu=menu_remap.txt` (controller 1's A -> key J), `!host=1`, `!keys=J`: the game must
  read A, with `!keys=X` (the old key) not. The same menu sets supersampling 4x and SMAA: the Vulkan worker thread
  makes their pipelines (and SMAA's textures) while the game is paused, the menu waits for them, and with
  `FZGX_PIPELINES=wait` and `--perf` the game thread makes no pipeline at all ("[perf] pipelines created 0"; 6 before
  the menu waited). A fourth run (`tests/app/menu_wait.txt`, the boot in a window that is never shown) makes the
  worker slow (`FZGX_PIPELINE_DELAY_MS=40`, as a cold driver shader cache): the menu waits about a second, draws
  "Preparing graphics...", and the game thread still makes none. Every run's `menu: setting changed` lines (0.9.1)
  are exactly the menu's changes, each printed while the menu closes: none without the menu, `internal_scale: 2 -> 3`
  (scale), `edge_smoothing: off -> ssaa4`, `post_smoothing: off -> smaa` and `input.ini [port1] a.key: X -> J`
  (remap), the two smoothing lines (the fourth run).
- Anti-aliasing (0.3.0): `app_fps_counter_smaa` (the counter's details name SMAA) and `app_fps_counter_smaa_fail`
  (`FZGX_FORCE_SMAA_FAIL=1`: SMAA cannot run, the details do not name it); `app_aa_fallbacks` (+ `_gl`,
  `tests/app/check_aa_fallbacks.cmake`): edge smoothing that went off at the start (`FZGX_FORCE_EDGE_FAIL=1`) runs
  again after the in-game menu changes the internal resolution, SMAA that cannot run leaves the pictures unsmoothed and
  FXAA chosen after it still smooths them, and `!expect-post=smaa` fails (exit code 1) while SMAA cannot run.
- `app_launcher_menu` (needs `FZGX_DATA`): the launcher starts the game in a hidden window, `!menu` opens the real menu
  loop (Vulkan overlay over the paused game's picture), `FZGX_MENU_TEST=close:60` closes it, the game reaches frame 400.
- `app_launcher_restart` (needs `FZGX_DATA`): the same with `FZGX_MENU_TEST=restart:20`: the program ends, starts again
  with `--no-launcher`, and the new run's menu closes and reaches frame 400 (two session logs); the first run's
  session log has `menu: restart: the program starts again when this one has ended` before `menu: closed (restart)`
  (0.9.1), the restarted run's log does not.
- `app_launcher_aspect`, `app_launcher_aspect_normal`, `app_launcher_aspect_saved`, `app_launcher_aspect_reload`,
  `app_launcher_aspect_other_card` (need `FZGX_DATA`): the aspect ratio chosen in the launcher and the kept Wide Screen
  request (`wide_screen_request`) over two or three player-style starts, with the player's Normal on OPTIONS > Screen
  Mode, game data saved with Wide Screen, the same card loaded again and another card (docs/WIDESCREEN.md "Tests").
- By hand: `FZGX_VK_VALIDATE=1` with the window tests (launcher, in-game menu): no validation messages; extraction from
  the disc image through the Game page with a script (`click game.disc`, `text <disc>`, `click game.extract`,
  `wait-idle`, `expect-ready 1`) into a scratch data folder (`--data`).
- Integration: every launcher page at 800x600, 1280x720 and an ultrawide size
  and every in-game menu page over a widened, unlocked race dumped and looked at; a hand-edited `settings.ini` with
  every value changed survives the launcher (headless and in a hidden window) byte for byte, wrong values are
  corrected with a line in the log; the start decision (`--no-launcher`, `show_at_start = 0`, `--launcher`, the
  default) checked in hidden windows (`FZGX_HIDDEN_WINDOW=1`, below); Restart now keeps the command line's options
  and adds `--no-launcher`; a Grand Prix race in a hidden window at 21:9, unlocked, with the menu changing it to 32:9,
  under `FZGX_VK_VALIDATE=1`: no validation messages, game state identical to the fixed 60 / 16:9 window run.
- `FZGX_LAUNCHER_TEST=script:FILE` (development): the launcher in the hidden window runs the UI script FILE (the
  commands of `src/app/ui/launcher.h`, each frame presented in the window as the launcher's loop does; `click start` /
  `click quit` leave it, its end = Quit). When the launcher opens again in the same run (a switch of the graphics API
  that failed) the script goes on after the line that left it. Extra commands for the graphics API: `expect-backend
  vulkan|opengl` (the page's choice), `expect-api Vulkan|OpenGL` (the API the renderer runs), `expect-notice TEXT`;
  for the sound card (0.9.1; also in the in-game menu's scripts): `expect-audio-notice TEXT|none` (the Audio page's
  line under Output device contains TEXT, or there is none; `click audio.device` opens the device list, `click
  audio.device.default` / `audio.device.N` chooses the system's default / the list's Nth device); for gamepads: `pad
  NAME [P]` / `pad-hold NAME [P]` / `pad-release NAME [P]` (a button of `FZGX_TEST_VIRTUAL_PAD`'s virtual gamepad P,
  default 1, waiting until the UI's gamepad navigation has it), `expect-page NAME`, `expect-smooth N MS` (N frames, none
  longer than MS ms); for the layout (also in `--ui-dump` scripts): `hover NAME` (the mouse rests on a widget, or on a
  form row's label `row:<label>`, until its tooltip shows), `status TEXT` (the bottom bar's status line shows TEXT).
- Gamepads (0.2.1; docs/INPUT_AND_SAVES.md "Threads / SDL", "Older gamepads"): `app_launcher_gamepad`
  (`tests/app/check_launcher_gamepad.cmake`, `launcher_gamepad.txt`; no game data): in the hidden window two identical
  virtual gamepads (`FZGX_TEST_VIRTUAL_PAD=slow:500@300,pads:2`), the first one's update in SDL sleeping 500 ms every
  0.3 s: the first navigates to the Graphics page (D-pad, A), the second on to the Audio page (every gamepad navigates),
  150 frames take at most 250 ms each (the launcher never waits for SDL's gamepads; about 22 ms measured), the Controls
  page's "Older gamepads (DirectInput)" restarts SDL's gamepads with DirectInput on (both virtual gamepads come back
  with their ids and work), settings.ini keeps `[controls] older_gamepads = 1` and the next start sets DirectInput on
  before SDL starts; then the focus on Keyboard (clicked twice), the mouse pointer on the controller picture
  (`controls.portview`): D-pad and A change nothing (no capture, input.ini's `[port1]` still `enabled = 1`,
  `keyboard = 1`); with the pointer off it (`controls.reset`) left and A switch controller 1 off (and A on again); the
  pointer left on the picture's spot while the script shows Audio, a gamepad then opens Controls and goes on to Saves
  (a pointer that did not move since the gamepad's last move does not stop it).
  `app_menu_combo` (`tests/app/test_menu_combo.cpp`): the in-game menu's gamepad combination with made-up events,
  and which gamepad presses close the menu (not Start while the pointer is on the controller picture).
  `app_settings`: `older_gamepads` off by default, its round trip, `[controls]` between `[audio]` and `[hotkeys]`.
- `FZGX_HIDDEN_WINDOW=1` (development): the window is never shown, also without `FZGX_LAUNCHER_TEST`; for start-up
  checks of unattended runs (the launcher prints "launcher: open" when it comes up; a hidden launcher waits). A
  window nobody sees (this, set to any value, or `FZGX_LAUNCHER_TEST`) shows no message boxes either (start-up errors,
  the fallback, the disc image dialog, the damaged-save messages) and is an unattended run as `--headless` is
  (0.8.1): a crash, a fatal error or a hang writes its report and ends the program with its exit code without a message
  box, and the system's error windows are off (docs/DIAGNOSTICS.md "Crash and hang reports", "Unattended runs"); the
  session log says `unattended: the window is never shown (FZGX_HIDDEN_WINDOW)`. Long play runs its sessions so
  (`tools/perf/longplay.py --window hidden`).
- `FZGX_IEEE_DENORMALS=1` (development, 0.8.1; for comparisons only): the game computes with the host's IEEE floats
  and their denormals, as the port did before 0.8.1, instead of the console's non-IEEE float mode (MXCSR.FTZ from the
  game's OSInit on; docs/FLOATS.md, docs/PROBLEMS.md P-300). Used to tell whether a changed result comes from
  the float mode (the same run with the switch gives the 0.8.0 result). The session log says
  `float mode: FZGX_IEEE_DENORMALS=1 (development): ...`; a comparison with the original's state must not have it set
  (the original computes in the console's mode). ctest `float_mode_ieee`.
- `FZGX_DENORMAL_OPERANDS_ZERO=1` (development, 0.8.1): the float mode also zeroes denormal operands (MXCSR.DAZ, which
  the console does not do; what ARM64's FPCR.FZ would do); the session log says so. ctest `float_mode_daz`.
- `FZGX_DRAW_TRACE=<first>-<last>` (development, 0.8.1; docs/RENDERER.md "Constant destination alpha"): one line per GX
  draw of the renderer's pictures `first`..`last` (its fixed-function state, TEV stages and textures);
  `FZGX_DRAW_PROBE=x,y[;x,y...]` adds the EFB pixels at those native positions read back after every traced draw (up to
  8), `FZGX_DRAW_TRACE_OUT=<file>` writes the lines to a file instead of standard error, `FZGX_DRAW_TRACE_TEX=<folder>`
  writes level 0 of every traced texture, decoded on the CPU, once per texture. Off (one look at the variable at the
  start) unless set.
- `FZGX_VK_NO_DUAL_SRC=1` (development, 0.8.1; docs/RENDERER.md "Constant destination alpha"): Vulkan makes its
  device without the `dualSrcBlend` feature, as on a GPU that lacks it, so constant destination alpha takes the
  fallback (the TEV's alpha times the constant: the pictures of 0.8.0) and the fallback can be tested on any GPU; the
  session log says `render: no dual-source blending (FZGX_VK_NO_DUAL_SRC): ...`. OpenGL ignores it (every OpenGL 3.3+
  has dual-source blending). ctest `render_gx_scene_alpha_rules_no_dual_src` (with the validation layer).
- `FZGX_ARENA_AT=<hex address>` (development, 0.8.1; Windows only so far): the game's memory (the arena: its heaps,
  whose cell headers hold the program's own pointers, src/game/dol/osalloc.h) is placed at that address instead of where
  the C library's heap puts it, so that a value the game reads past the end of a heap block (the next cell's header:
  docs/PROBLEMS.md P-301, P-920) is the same in every run instead of following the addresses the system gives the
  process. The program prints `arena: at 0x...` on standard output and stops with a message on standard error when
  the address cannot be had (and on other systems). Two runs of one scenario under two addresses show such reads: at
  0x30000000000 the low half of every pointer is a small number (it reads as a tiny float, as a console address
  does), at 0x300E0000000 it reads as a float of magnitude 2^65 or more. ctest
  `scenario_gp_ending_35_silver_rat_heap_same` (sweep tier).
- The graphics API (tests/app/run_launcher.cmake, all hidden or headless): `app_settings` (both names, the
  help text, any case, an unknown name -> vulkan with a warning, `Apply::Restart`); `app_launcher_script` (the Graphics
  page: choosing OpenGL waits for Start game, Vulkan again does not, OpenGL saved); `app_launcher_pages_gl`,
  `app_launcher_start_gl`, `app_launcher_menu_gl`, `app_launcher_restart_gl` (as their Vulkan twins with
  `--renderer opengl`: the OpenGL overlay in the window, the in-game menu over the paused game, both runs of the
  restart on OpenGL); `app_launcher_window_gl` (settings.ini chooses OpenGL in a player's run; it stays chosen, and
  the output has `render: OpenGL started in N ms: ...` and `graphics: OpenGL started in N ms (...)`, 0.9.1);
  `app_launcher_fallback` (`FZGX_FORCE_VULKAN_FAIL=1` in a player's run: the window is made again for OpenGL, the
  launcher opens with the notice, settings.ini keeps vulkan), `app_launcher_fallback_start` (a player-style start -
  the launcher's test mode - starts the game and plays 240 frames on OpenGL); `app_launcher_no_graphics` (both forced
  to fail: exit 1 with the message, no box); `app_launcher_menu_api` / `_gl` (headless in-game menu: choosing the other
  API offers Restart now, the API in use again does not; Restart now saves it, and the restart's command line - printed
  with `FZGX_MENU_TEST=dry-restart` instead of started - leaves `--renderer` out) and `app_launcher_menu_api_fallback`
  (after a fallback - a player-style start in the hidden window - neither API needs a restart). The OpenGL tests are
  skipped without an OpenGL 4.1 core context.
- No fallback in headless and scripted runs: `app_launcher_no_fallback_headless`
  (`--headless`, `FZGX_FORCE_VULKAN_FAIL=1`), `_scripted` (a hidden window with `--frames`), `_renderer` (`--renderer
  opengl` with `FZGX_FORCE_OPENGL_FAIL=1`: Vulkan is not tried either) and `_scenario`
  (`tests/scenarios/run_scenario.cmake` itself): a non-zero exit, "<API> could not start: made to fail on purpose ..." on stderr and in the session log, no
  "is tried for this run" and no game frame. `run_scenario.cmake` and `tests/parity/check_*.cmake` also fail a run whose
  output has the fallback's line ("... is tried for this run").
- The launcher's switch of the graphics API (`FZGX_LAUNCHER_TEST=script:FILE`):
  `app_launcher_switch` (the script chooses OpenGL and presses Start game: "launcher: the graphics API switches from
  Vulkan to OpenGL (window W x H at X,Y, mode)", the new window at the same place, 240 frames on OpenGL, the session
  log's one "graphics API:" line says "OpenGL ...; the setting, switched from Vulkan in the launcher", settings.ini
  opengl), `app_launcher_switch_fail` (OpenGL made to fail at its context, `FZGX_GL_FAIL_AT=context`: "back to Vulkan",
  the launcher opens again with the notice, its choice back on vulkan; Start game plays on Vulkan; settings.ini vulkan),
  `app_launcher_switch_fail_vk` (settings.ini chooses OpenGL, the script Vulkan, `FZGX_FORCE_VULKAN_FAIL=1`: back on
  OpenGL, settings.ini opengl). Every launcher test also checks that each session log has at most one
  "graphics API:" line.
- The frame-rate counter: `app_settings` (its four keys: defaults, round trip, names in any case, wrong
  names -> the defaults with a warning, all live); `app_launcher_script` (Graphics page: Show, the top-left corner;
  Hotkeys page: F9; settings.ini has them); `app_fps_counter` and `app_fps_counter_gl` (`tests/app/fps_counter.txt`,
  `check_fps_counter.cmake`: in a hidden 1280x720 window, `FZGX_FPS_TEST=1`: off, then F10 posted as Windows sends
  it -> top-right with the details, the in-game menu's UI script -> "FPS only" bottom-left, F10 -> hidden, the choices
  in settings.ini; the same run without `FZGX_FPS_TEST`: never shown; the game's frame dumps of both runs identical;
  0.9.1: in both runs the in-game menu's two changes are the only `menu: setting changed` lines,
  `fps_counter_detail: details -> fps` and `fps_counter_corner: top-right -> bottom-left`: F10's toggles are not the
  menu's).
  By hand: the counter over the paused in-game menu and over an unlocked race at 1920x1080 on OpenGL
  (`FZGX_GL_WINDOW_DUMP`), a problem report's `state.txt` line. `vk_guard.py compare` (Vulkan, default settings):
  exit 0 against a reference of a797cd5 recorded on the same graphics driver (a reference of an older driver now
  differs in 7 race pictures for a797cd5 itself).
- The other graphics options (0.4.0; tests/cmake/v040_*.cmake, docs/RENDERER.md "Texture options", "Shadow pass",
  "The window's picture (0.4.0)", "Console colours (0.4.0)", "Every 0.4.0 option at once"): `app_settings` (every new
  key's default, names, range and clamping, wrong values -> the default with a warning, a 0.3.0 settings.ini -
  `tests/app/settings_v030.ini`, its exact text - loads with every value kept and the new keys at their defaults,
  round trips, the command-line switches); `app_ingame_menu_picture` (+ `_gl`; `menu_picture.txt`): the Sharpening
  slider clicked to 50 %, the Brightness slider given +20 by keyboard, both saved, the window's picture after the menu
  is the one of those values, and the menu drawn over black is mostly see-through while the Sharpening slider is held
  (`mouse-down`; `tests/app/check_see_through.py`: the median brightness 38 -> 13 -> 38); `app_window_passes` (+ `_gl`;
  `_real`, `_real_gl` full): the window passes in a hidden window; `app_fps_counter_textures` (+ `_gl_plain41`): the
  counter's details say "AF 16x · nearest" (plain 4.1: "nearest" only); `app_ingame_menu_shadow_wait`
  (`menu_shadow_wait.txt`): with MSAA 4x and a slow pipeline worker the menu raises the shadow quality and waits for the
  shadow pass's pipelines, none made on the game thread; the render scenes `render_gx_scene_textures`,
  `_shadow`, `_window`, `_console_colour` and `_v040_all` (each on Vulkan, OpenGL and plain 4.1, some with MSAA 4x,
  supersampling or the ultrawide EFB); full tier: the race scenarios `scenario_texture_options_*`,
  `scenario_shadow_quality_*`, `render_pipelines_msaa4_shadow_live` (+ `_decline`), `scenario_story_chapter2_shadow_*`,
  `scenario_interp_shadow_*`,
  `scenario_picture_live*`, `scenario_console_colour_live*`, `scenario_v040_all_options*` (the game state and files of
  a race with every option on equal those without) and `scenario_lod_costs_realtime` (+ `_measured`: in real time the
  stored draw times are 0, and with `--lod-costs measured` some are not). `app_ingame_menu`'s 2x -> 3x run prints
  "shadows drawn again: 1" and its game state stays that of the run without the menu.
- Development switches: `FZGX_FORCE_VULKAN_FAIL=1` / `FZGX_FORCE_OPENGL_FAIL=1` (that API's renderer fails to start on
  purpose, after its window was made; `FZGX_GL_FAIL_AT=<stage>` makes the OpenGL backend itself fail, docs/RENDERER.md),
  `FZGX_MENU_TEST=dry-restart` (Restart now prints "menu: restart (dry run): <command line>" instead of starting the
  program), the UI scripts' `expect-restart 0|1`, `expect-backend`, `expect-api`, `expect-notice`
  (src/app/ui/launcher.h); `FZGX_FORCE_EDGE_FAIL=N` (Vulkan: the next N multisampled EFBs are not made, as without
  the video memory) and `FZGX_FORCE_SMAA_FAIL=1` (both APIs: SMAA's textures are not made; docs/RENDERER.md
  "Anti-aliasing"); `FZGX_VK_WINDOW_DUMP=<file.png>` (0.4.0, as OpenGL's `FZGX_GL_WINDOW_DUMP`: what each present puts
  into the window, the UI included; a name with `%d`: only the presents with the UI, numbered; docs/RENDERER.md "The
  window's picture (0.4.0)").
- When the game window is not in front (0.9.0; tests/cmake/v090_focus.cmake): `app_settings_focus` (quick;
  `tests/app/test_settings_focus.cpp`: `[game] when_not_in_front`, `keep_running` by default, `pause`, round trip,
  names in any case, a bad value, an older file without the key, applies at once; which runs Pause applies to and
  the reason for the others: a window nobody sees that is not scripted never pauses), `app_launcher_focus` (quick;
  `tests/app/check_focus.cmake` launcher with `tests/app/launcher_focus.txt`: the Game page's row headless, Keep running
  -> Pause -> Keep running saved in settings.ini, pictures `launcher_focus_pause.png` / `_help.png` / `_keep.png`),
  `app_focus_pause` (full tier, needs `FZGX_DATA` and Python; `check_focus.cmake` pause):
  `tests/app/ingame_menu_race.txt` headless in virtual time - the in-game menu sets Pause (`menu_focus_pause.txt`),
  `!not-in-front=50` stops the game (the same retrace before and after, at least 0.4 s), the menu sets Keep running
  again (`menu_focus_keep.txt`), `!not-in-front=20` runs on and `!report` writes its report; a second run with
  `!not-in-front=50` and the default runs on; the game state of every race frame and the sound stay identical to a run
  without either; two runs with the host's keyboard holding A, one with a pause, keep the same game state (a button
  held through the pause still counts); then the pause in a window nobody sees (`FZGX_HIDDEN_WINDOW=1`: the lines in
  the session log, and with `FZGX_VK_WINDOW_DUMP=.../ui_%d.png` more presents with the UI than the same run without
  the pause: the paused picture with its notice was presented), the real pause (`FZGX_FOCUS_TEST=1000`: the hidden
  window never has the focus, the game pauses without "(simulated)" and the program is asked to quit 1 s later:
  "asked to quit while the game is paused", exit 0, both lines in the session log) and a player-style start in a
  window nobody sees (`FZGX_LAUNCHER_TEST=start:30`, with `--frames` a scripted run) with Pause in settings.ini: it
  plays on and says the setting does not apply. 0.9.1: the first run's output has `menu: setting changed:
  settings.ini [game] when_not_in_front: keep_running -> pause` (first visit) and `... pause -> keep_running` (second
  visit), the runs without the menu have none, and the window run's session log has the first.
- The sound card chosen by its name (0.9.1; tests/cmake/v091_audio.cmake; SDL's silent dummy driver,
  `SDL_AUDIO_DRIVER=dummy`, so no real sound card plays): `app_launcher_audio_notice` (quick;
  `tests/app/check_launcher_audio_notice.cmake`, `tests/app/launcher_audio_notice.txt`): the launcher in a hidden
  window, settings.ini choosing a device by a name that is not connected: the Audio page says the default device plays
  instead; after the connected device or the system's default is chosen there is no such line.
  `app_audio_device_follow` (full; `tests/app/check_audio_device.cmake`, `tests/app/audio_device_race.txt`): a race in
  a hidden window, its device chosen by its name, "unplugged" and "plugged in" again by `!audio-device=gone` / `back`,
  the in-game menu's Audio page after each (`audio_notice_gone.txt`, `audio_notice_back.txt`): the page's line, the
  session log's `audio: output device now ...` lines, and the game state and the sound written out identical to the
  same race without the device's moves. `audio_device_switch` (quick, tests/audio): the same rules without the
  program, with a test list of the devices and pushed device events (docs/AUDIO.md "The sound card").

Every existing test is unchanged: headless runs never read the settings files and start in the same order as before;
the UI is never drawn into anything the game or the tests read.

### Development switches (environment variables)

Every `FZGX_*` environment variable the program reads, for development and tests only (a player never needs one:
the settings and the command line are the player's way). Set one for a run, e.g. in Git Bash
`FZGX_VK_VALIDATE=1 ProjectZero.exe ...`, in PowerShell `$env:FZGX_VK_VALIDATE = "1"` first. On / off switches are
on with `1` (most take any value but `0`). The ctest `docs_check` fails when the program reads a name this table
does not have, or the table keeps a name no source file reads any more. The variables the tests and tools read
themselves (such as `FZGX_DATA`, docs/TESTING.md) are not in it.

| variable | what it does | more |
|---|---|---|
| `FZGX_ARENA_AT=<hex address>` | places the game's memory (the arena, its heaps) at that address, so that a read past the end of a heap block gives the same value in every run; stops with a message when the address cannot be had (Windows only) | above, "Tests"; docs/PROBLEMS.md P-301, P-920 |
| `FZGX_ASPECT=<W:H or a number>` | a wider race picture for runs that set none (headless and scripted runs without `--aspect`); more than 16:9 only | docs/WIDESCREEN.md |
| `FZGX_AUDIO_TRACE=1` | prints the streams, voices and effects started, stopped and changed, stamped with the audio time | docs/AUDIO.md |
| `FZGX_CAPTURE_DUMP=<folder>` | writes every picture the game copies back from the graphics card (the staff roll's race photos) as `copy_readback_<n>.png` into the folder | docs/DIAGNOSTICS.md, docs/RENDERER.md |
| `FZGX_DENORMAL_OPERANDS_ZERO=1` | the game's float mode also treats denormal operands as zero (MXCSR.DAZ; x86-64) | docs/FLOATS.md |
| `FZGX_DEV_HEAP_GUARD=0`, `1`, `2` | the checking build only (`-DFZGX_SANITIZE=address`): what the heap guard poisons in the game's heaps; 2 (the default) the cell headers, the free cells and the tail of every block past the size the game asked for, 1 the headers and the free cells, 0 nothing | docs/OUT_OF_BOUNDS.md |
| `FZGX_DRAW_PROBE=x,y[;x,y...]` | with `FZGX_DRAW_TRACE`: the EFB pixels at those native positions, read back after every traced draw (up to 8) | docs/RENDERER.md "Constant destination alpha" |
| `FZGX_DRAW_TRACE=<first>-<last>` | one line per GX draw of those renderer pictures: its fixed-function state, TEV stages and textures | docs/RENDERER.md "Constant destination alpha" |
| `FZGX_DRAW_TRACE_OUT=<file>` | with `FZGX_DRAW_TRACE`: the lines go into the file instead of standard error | docs/RENDERER.md |
| `FZGX_DRAW_TRACE_TEX=<folder>` | with `FZGX_DRAW_TRACE`: level 0 of every traced texture as a PNG file in the folder (once per texture) | docs/RENDERER.md |
| `FZGX_FAKE_CPU_WITHOUT_FMA=1` | the processor check acts as on a processor without FMA3: the message and exit code 3 | ctest `app_cpu_check` |
| `FZGX_FOCUS_TEST=MS` | the setting Pause (when the game window is not in front) also applies to a window nobody sees or a scripted run's; MS ms after a real pause began the program is asked to quit | above, "When the game window is not in front" (technical part), "Tests" |
| `FZGX_FORCE_EDGE_FAIL=N` | Vulkan: the next N multisampled EFBs are not made, as when the video memory runs out (edge smoothing falls back) | docs/RENDERER.md "Anti-aliasing" |
| `FZGX_FORCE_OPENGL_FAIL=1` | the OpenGL renderer fails to start on purpose, after its window was made (the fallback's tests) | above, "Graphics API" |
| `FZGX_FORCE_SMAA_FAIL=1` | SMAA's textures are not made (both APIs): post-process smoothing SMAA cannot run | docs/RENDERER.md "Anti-aliasing" |
| `FZGX_FORCE_VULKAN_FAIL=1` | the Vulkan renderer fails to start on purpose, after its window was made (the fallback's tests) | above, "Graphics API" |
| `FZGX_FPS_TEST=1` | a scripted run shows the frame-rate counter and lets its hotkey switch it (otherwise only a player's window does) | above, "The frame-rate counter's code" |
| `FZGX_GL_DEBUG=1` | OpenGL: a debug context, the driver's messages as they come (synchronous), every warning | docs/RENDERER.md |
| `FZGX_GL_EDGE_ALIASED_BLENDS=1` | OpenGL with edge smoothing: the blended draws without multisampling, so that two runs' pictures are identical (tests) | docs/RENDERER.md |
| `FZGX_GL_FAIL_AT=<stage>` | OpenGL's start fails right after that stage (`context`, `features`, `buffers`, `programs`, `efb`): the clean-up and the fallback are tested with it | docs/RENDERER.md |
| `FZGX_GL_IMGUI_DRAW=1` | OpenGL: the launcher and menus drawn by Dear ImGui's own OpenGL renderer instead of the program's (pictures and times to compare with) | docs/RENDERER.md |
| `FZGX_GL_NO_PRESENTER=1` | OpenGL: the game's thread swaps the window's buffers itself, without the presenter thread (measurements, or a driver that refuses it) | docs/RENDERER.md |
| `FZGX_GL_PLAIN41=1` | OpenGL: none of the newer features, only plain OpenGL 4.1 (the path for older drivers) | docs/RENDERER.md |
| `FZGX_GL_UI_TIMING=1` | OpenGL: the CPU time of the launcher's and menus' drawing, printed at the end | docs/RENDERER.md |
| `FZGX_GL_VERBOSE=1` | OpenGL: the version and features at the start, the plain path's draws per batch and the presenter's times at the end | docs/RENDERER.md |
| `FZGX_GL_WINDOW_DUMP=<file.png>` | OpenGL: what each present put into the window (the last one; a name with `%d`: the presents with the UI, numbered) | docs/RENDERER.md |
| `FZGX_HEAP_HISTO=<frame>[,<frame>...]` | with `--mem-log`: at those frames also the C heap's blocks by size and the committed address space (region files next to the log) | docs/STATUS.md, docs/PROBLEMS.md |
| `FZGX_HIDDEN_WINDOW=1` | the window is never shown (any value): an unattended run, as `--headless`, with no message boxes | above, "Tests" |
| `FZGX_HUD_SPREAD=<0..1>` | with `FZGX_ASPECT`: the race HUD from the 16:9 middle (0) to the screen's edges (1) | docs/WIDESCREEN.md |
| `FZGX_IEEE_DENORMALS=1` | the game computes with the host's IEEE floats (denormals kept) instead of the console's float mode: for comparisons only | above, "Tests"; docs/FLOATS.md |
| `FZGX_INPUT_THREAD=0` | SDL's gamepads are updated on the game's thread as before the input thread (comparisons) | docs/INPUT_AND_SAVES.md |
| `FZGX_INTERP_CORRECT=1` | the in-between pictures' corrections are made at t = 1 too (checks the correction code with `--interp 1`) | docs/FRAMERATE.md |
| `FZGX_INTERP_NO_NEW_TAGS=1` | the tags added for the unlocked frame rate in 0.2.0 (`GXPortInterpObjectEx`, Queue / Dequeue, Anchor2D, TexScroll) are ignored: the in-between pictures of 0.1.9 | docs/FRAMERATE.md |
| `FZGX_LAUNCHER_TEST=quit:N`, `start:N`, `script:FILE` | the launcher in a window that is never shown: Quit or Start game after N frames, or the UI script FILE | above, "Tests" |
| `FZGX_MENU_TEST=close:N`, `restart:N`, `dry-restart` | the in-game menu: Back to the game or Restart now after N menu frames; Restart now prints its command line instead of starting it | above, "Development commands of input scripts" |
| `FZGX_PARITY_DEBUG=<from>,<to>` | in those race frames of a comparison run the program calls the empty function `parity_debug_frame`, a place for lldb's breakpoint | docs/TESTING.md |
| `FZGX_PARITY_JITTER=N` | moves every float field of every machine by N units in the last place after the resync (noise calibration) | docs/TESTING.md |
| `FZGX_PILOT_BOOST=<energy>,<max steer>,<lap>` | the development pilot (`!pilot`) boosts while its energy is above that | docs/STATUS.md |
| `FZGX_PILOT_CAPSULE_ANGLE=<radians>` | the pilot steers only for the capsules that lie within that angle of the course's direction | docs/STATUS.md |
| `FZGX_PILOT_HUNT=<range>,<frames>,<pause>` | the pilot's spin attacks (`!pilot-hunt`): range, length and pause | docs/STATUS.md |
| `FZGX_PILOT_LOG=1` | the pilot prints what it sees (also the lap and distance of a machine the computer drives) | docs/STATUS.md |
| `FZGX_PILOT_MAXSPEED=<km/h>` | the pilot lets go of A above that speed (a calmer drive) | docs/STATUS.md |
| `FZGX_PILOT_SNAKE=<amount>,<max steer>,<min speed>,<energy>` | the pilot's snaking (`!pilot-snake`) | docs/STATUS.md |
| `FZGX_PILOT_TRACK=<gain>,<lookahead>` | how the pilot follows the course (tuning) | docs/STATUS.md |
| `FZGX_PIPELINES=off`, `wait` | Vulkan: no pipelines made ahead of time, or the start waits until the worker made every known one | docs/RENDERER.md |
| `FZGX_PIPELINE_DELAY_MS=N` | Vulkan: the pipeline worker waits N ms more for each pipeline, as with a cold driver cache | docs/RENDERER.md |
| `FZGX_PIPELINE_KEYS_OUT=<file>` | Vulkan: records the pipeline keys the run needs into the file (for the list made ahead of time) | docs/RENDERER.md |
| `FZGX_SHADOW_PASS_WAIT=0` | Vulkan: a headless run does not wait for the shadow pass's pipelines either (normal shadows until the worker made them, as in a player's window) | docs/RENDERER.md |
| `FZGX_STALL_FORCE=1` | the stall catcher runs in headless runs too | docs/DIAGNOSTICS.md "Stalls" |
| `FZGX_STALL_LOADING_PER_MINUTE=N` | how many loading pauses a minute get a line (0: none) | docs/DIAGNOSTICS.md "Stalls" |
| `FZGX_STALL_MS=<ms>[,<ms>]` | when the stall catcher looks at a late picture (default 150 and 300 ms; 0: off) | docs/DIAGNOSTICS.md "Stalls" |
| `FZGX_STALL_PER_MINUTE=N` | how many full looks a minute the stall catcher makes (default 4) | docs/DIAGNOSTICS.md "Stalls" |
| `FZGX_TEST_STALL=<ms>@<frame>[-<to>][:<marker>][;...]` | the game thread stops for that long at that frame (or at every frame of a range), for the stall catcher's and the session log's tests | docs/DIAGNOSTICS.md "Stalls" |
| `FZGX_TEST_VIRTUAL_PAD=1`..`4`, `slow:<ms>[@<period>]`, `,pads:<n>`, `none` | only SDL virtual gamepads, no real ones: 1 to 4 of them, one whose update is slow on purpose, or none | above, "Tests"; docs/INPUT_AND_SAVES.md |
| `FZGX_VK_DEVICE=N` | Vulkan uses the system's device N (counted from 0) when it can run the game, instead of the best one | |
| `FZGX_VK_NO_DUAL_SRC=1` | Vulkan draws without dual-source blending (the fallback for cards without it) | above, "Tests"; docs/RENDERER.md |
| `FZGX_VK_VALIDATE=1` | Vulkan's validation layer (from the Vulkan SDK) is switched on | docs/RENDERER.md |
| `FZGX_VK_VERBOSE=1` | prints the Vulkan device in use | |
| `FZGX_VK_WINDOW_DUMP=<file.png>` | Vulkan: what each present put into the window (as `FZGX_GL_WINDOW_DUMP`) | docs/RENDERER.md "The window's picture (0.4.0)" |
