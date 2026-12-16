# Audio

Native implementation of the audio APIs the game uses: Nintendo SDK AX (+ AXFX effects, MIX, AXART
articulation), AI, AR, ARQ, and the CRI ADX middleware subset (ADXT / ADXM / AHX). Read
[ARCHITECTURE.md](ARCHITECTURE.md) "Audio" and "Execution model" first.

## Status (keep current)

| part | state |
|---|---|
| identification of the audio API (`tools/decomp/names/dol_audio.csv`) | done (AX, AXFX, MIX, AXART, AR/ARQ, CRI; corrections of mis-labelled functions) |
| headers `include/dolphin/{ax,axfx,mix,axart,ai,ar,arq}.h`, `include/cri/cri_adxt.h` | done |
| AR / ARQ / AI + SDL3 output + service loop (`src/port/audio/{ar,output}.cpp`) | done |
| The sound card chosen by its name follows the devices that come and go: unplugged, the default device plays; connected again (also one missing at the start), back to it (`src/port/audio/output.cpp` `check_output_device`; "The sound card" below) | done (0.9.1, tests `audio`, `audio_device_switch`, `app_audio_device_follow`, `app_launcher_audio_notice`) |
| AX voices + mixer (`ax.cpp`): ADPCM/PCM8/PCM16 from ARAM, loops, SRC (none/linear/4-tap), envelope, LPF, ITD, 9 buses with ramps, de-pop ramps, aux A/B with the console's 10 ms return latency, the console's command-list order (surround bus of the previous frame into L/R), the DSP compressor, profile; DPL2 approximated | done |
| MIX (`mix.cpp`): exact port of this SDK generation's level/ramp rules; tables computed (verified equal to the console tables), DPL2 tables as initializers | done |
| AXART (`axart.cpp`): exact evaluation rules and tables; AXART3D approximated (the game links no 3D articulator init) | done |
| AXFX (`axfx.cpp`): reverb std/hi, chorus, delay: the console library's algorithms (from the main.dol assembly), quirks included | done (2026-10-21) |
| CRI ADX decoder + AHX decoder (`src/port/cri/cri_codec.cpp`) | done: all 90 ADX and 947 AHX files of the disc decode in full |
| ADXT/ADXM player (`src/port/cri/adxt.cpp`): DVD streaming, loops, stream voices into the AX bus | done (streaming test against the data folder) |
| Sofdec movie player (`src/port/cri/mwsfd.cpp`): the ADX audio of the .sfd movies into the AX bus; the movie clock is its audio at the speaker when the picture is presented | done (2026-10-26, tests `mwsfd`, `mwsfd_device`, `scenario_movie_ending`; A/V sync checked in real time: "Checking movie A/V sync") |
| tests (`tests/audio/test_audio.cpp`) + `sndplay` tool | done: ADX/AHX, sasnd sound-effect banks (`normal_se/PACK*.bin`, all 490 waves), a bank wave played through an AX voice (bit-exact through the loop jump), reverb/chorus/delay impulse responses, aux latency, compressor table, 64-voice load test |
| performance | 64 looping ADPCM voices with 4-tap SRC, MIX, aux A reverb (hi) and the 48 kHz resampler: 28 ms per second of audio on one core (the test PC, RelWithDebInfo) |

Verified against the running game (2026-10-21, `ProjectZero --audio-out`, see "Checking the audio" below):
music streams play at the right speed and exactly at the level the game sets; sound effects with
their reverb tails match the original game's code (run by a development tool that is not published) within 0.1 dB per
30 ms window (boot sound, memory card prompt); no clipping, dropouts or repeating buffers in the
whole `title_to_race` scenario; two runs give byte-identical audio.

## Checking the audio

- `ProjectZero --headless --virtual-time --frames N --input <script> --audio-out FILE.wav` writes the mixed
  output (48 kHz stereo s16, what the device would play); the `[frame N]` lines every 600 frames
  give the position in the file (`audio S s`).
- `FZGX_AUDIO_TRACE=1` prints, stamped with the same audio time: ADXT starts/stops/pauses/volumes
  (file names), AX voice starts (format, SRC ratio, addresses, envelope, mixer bits and volumes)
  and ends (frames, peak after the envelope), aux callback changes and AXFX settings.
- In the `title_to_race` scenario the game sets up aux A = high-quality reverb (time 2 s, pre-delay
  30 ms, damping 0.5, coloration 0, mix 0.5) and aux B = delay (60/120/100 ms, feedback 20/20/0 %);
  music: adv_gc.adx (title), selector.adx (menus), course_view.adx, casino.adx + casino_b.adx (the
  final-lap music, started paused and switched to on the last lap), goal.adx; all at -8 dB
  (ADXT_SetOutVol -80). The countdown "3, 2, 1, GO" and the beeps are sasnd sound effects
  (44.1 kHz / 22.05 kHz waves); character voices (AHX) are only played by the interview module
  (rob.c's lip-sync start, `ADXT_StartFname` on stream 1; the winning module attaches the AHX decoder
  but starts no voice). Checked in `grand_prix_cup.txt`: the interview's
  voices match the files decoded by `sndplay` in pitch and length (waveform correlation 0.92-0.99 under
  the music), at the game's level (-2.0 dB).

## Checking movie A/V sync

The movie clock (`mwsfd.cpp`) is the movie's audio *at the speaker* when the picture is presented:
`mwPlyGetCurFrm` looks ahead to the next retrace (`vi::next_retrace_time()`, when the frame the game draws now is
presented) and asks the output which output frame will be at the speaker then (`audio::heard_out_frame()`: what the
device took minus what is still in its buffers); per AX frame the mixer leaves a mark (the movie position it started
from, how much it mixed) that turns that output frame into a movie position. With a device the AX frames run 50-70 ms
ahead of the speaker (the ring keeps ~50 ms, plus the device's buffer). Before (2026-10-26) the clock was the mixer's
position: every picture came 41-47 ms before its sound (the right frame on 0-2 % of the presents). Without a device
(headless, `--virtual-time`) the speaker is the mixer.

Tools:

- `ProjectZero --null-audio`: the output goes into a silent device that plays like a sound card, clocked by console time
  (`audio::use_null_device`): the device path (ring, device pacing, latency) without sound on the speakers, also
  headless; in virtual time it is deterministic.
- `ProjectZero --movie-sync FILE`: a CSV line per presented movie frame, `host_ms,movie,frame,audio_s,offset_ms,right_frame,
  output_latency_ms,clock` (offset = movie time at the speaker - middle of the frame on the screen, > 0: the picture is
  late; right_frame: the audio time lies in the frame's interval; clock: audio, or retrace after the audio's end), and
  per movie a summary line `# Sofdec sync ...` (also on stdout): offset mean/min/max, share of presents with the right
  frame, drift (slope of the offset over the movie, ms per minute), the first sound after the first picture, how long
  the last new frame stayed before the movie ended or was stopped.
- Real time, headless, no sound (the prologue and chapter 1's intro movie, about 3 minutes):
  `ProjectZero --data <data> --save <empty folder> --headless --null-audio --frames 11200 --input
  tests/scenarios/story_chapter1.txt --movie-sync sync.csv --perf-csv perf.csv`; a pilot's ending movie:
  `tests/scenarios/movie_ending.txt` (`!unlock-all`, PILOT PROFILES, Y: OCTOMAN's ending, 6700 frames). The ctest
  `scenario_movie_ending` runs the latter in virtual time with the null device and fails if a movie shows the right
  frame on less than 99 % of the presents, its mean offset is beyond half a frame or it drifts by more than 1 ms/min
  (`run_scenario.cmake -DMOVIE_SYNC=ON`).
- `test_mwsfd device` (ctest `mwsfd_device`, deterministic): ending/AGS through the null device with a 2 s pause and
  a 1 s stall of the game thread. `test_mwsfd realtime [sdl] [seconds]` (manual, real time): story01A through the null
  device, or with `sdl` through the sound card path of the output on SDL's silent "dummy" driver.

Results (2026-10-26; real time on a machine shared with up to 9 other game processes):

| run | offset mean (min, max) | right frame | drift |
|---|---|---|---|
| story00, real time, null device, old clock | -40.6 ms (-75, +11) | 1.4 % | |
| story00, real time, null device | +1.8 ms (-18, +56) | 95.4 % (98 % in the first 60 s; the late frames are game frames slowed by the load) | |
| story00 / story01A, virtual time, null device, old clock | -46.8 / -47.0 ms | 0.1 / 0.2 % | |
| story00 / story01A, virtual time, null device | +7.3 / +7.5 ms (-20, +16) | 100 % | 0.01 / 0.06 ms/min |
| ending/OCT (pilot profiles), virtual time, null device | +5.9 ms (-17, +14) | 100 % | 0.42 ms/min |
| `test_mwsfd realtime` (story01A, 15 s): null device / SDL dummy driver | -4.8 / +1.8 ms | 100 / 98.8 % | |

How a movie behaves:

- Every frame of a 29.97 fps movie is presented twice at 59.94 Hz and the audio time at each present lies in the
  frame's interval; the mean offset is a constant of each movie between -8.3 and +8.3 ms (the phase between the movie
  start and the retraces).
- Start: frame 0 (black in every movie of the disc) is handed out at once; the first sound reaches the speaker one
  output latency later (67 ms with the null device) and frame 1 follows the sound.
- End: every frame is shown; the player reports PLAYEND only when the audio was heard to its end (the clock then goes
  on with the retraces, e.g. the last second of ending/AGS has sound only). The game fades the picture and the volume
  out before the last frame and stops the player; what was mixed is already in the output, nothing is cut.
- Pause (`Pause(1)`, the DVD error screen): the picture freezes at once, the ~60 ms of sound already in the output
  play out, then both go on together (the frame due during that tail is skipped).
- A stalled game thread (a long frame, a debugger, a window drag): the device plays what it has (~50 ms) and then
  silence; the clock stops with the sound and the movie goes on from there in sync, no audio is lost (`mwsfd_device`).
- Not known to the clock: the swapchain's display latency (FIFO vsync presents at the screen's next refresh: the
  picture up to one refresh later) and the system mixer's latency behind SDL (the sound later by ~10-20 ms with WASAPI
  shared mode); they partly cancel. With the dummy driver and the null device the measured offsets are as above.

## sasnd sound-effect banks (`snd/normal_se/PACK0..3.bin`)

Read from the sasnd bank loader (main.dol `0x80066C14`, a second variant at `0x80065F34`) and the
voice key-on code (`0x8005DCEC`); `tests/audio/gcax_bank.h` documents the full layout. In short:
`gcaxDTPK` pack header (0xA0 bytes) -> `gcaxTBLD` chunk (copied to main memory: bank id, tone
count, offsets of the driver's sub-tables; `+0x38` -> wave table: last index, then 0x44-byte wave
entries for wave ids 0x100..) -> `gcaxPCMD` chunk (copied to ARAM with one ARQ request).
Wave entry: byte offset in PCMD, relative loop start / end AX addresses, AXPBADPCM (coefs, gain,
pred_scale, yn1, yn2) and AXPBADPCMLOOP blocks in AX order, flags (format: 0 PCM16, 1 PCM8,
2 DSP-ADPCM; bit 2 loop), sample rate, byte size. Key-on: ADPCM current = ARAM byte address * 2 + 2,
loop / end = ARAM byte address * 2 + entry value; PCM16 addresses = byte address / 2 + value. Wave ids
below 0x100 are synthetic waveforms (100- to 200-sample PCM16 cycles in a driver-owned ARAM block).

Random detune: a tone with `SasndTone.random_detune` set (21 tones, all in `normal_se/PACK1.bin`: 175-178, 180-186,
192, 195, 214-217, 222-225) gets a fine tune of `rand() % (2 * range) - range` 1/64 semitones at each key-on
(main.dol 0x8005DF58 in `sasnd_key_on`). Since 0.5.0 that is main.dol's own rand (`msl_rand`, `dol/msl_stdlib.c`,
MSL's generator at 0x80082908): the console's number sequence from its seed 1, one state for the whole program
(main.dol has no `srand`, and the sound driver is its only caller). Before 0.5.0 it was the Windows C library's
`rand`, so these race sound effects had other pitches than on the console.

### The synthesized waves (wave ids 1..0xFF)

sasnd_init copies 0x20E0 bytes to ARAM (`aram_synth`, after the 0x100 bytes of silence): 42 single cycles of 100
big-endian PCM16 samples (wave 1 is a sine, the others saw, square and noise-like shapes) and the 16 bytes after them
(the words 1, 2, 0, 0). Ids 1..42 loop one cycle, 43..84 two neighbouring cycles, 85.. 50 samples (`sasnd_key_on`,
`sasnd_se.c`). On the console the block is main.dol `.rodata` 0x80092D40 (the pointer is `.sdata2` 0x801A7348); since
0.5.0 the application reads it from the user's `sys/main.dol` (`src/app/dol_assets.cpp`, SHA-1 checked; silence when
it cannot), so ARAM holds the console's bytes. Before 0.5.0 the block was silence.

No sound of F-Zero GX plays them, so this changes nothing that is heard (ctest `audio_synth_waves_unused`,
`tests/audio/test_synth_waves.cpp`, over PACK0-3): the only tone naming a synthesized wave is program bank 0 /
program 0 / layer 0 / tone 0 of each bank (wave 1, a default sine). Program 0 is played only by channels without
`SASND_CH_FIXED_PROGRAM`, i.e. song 0's one channel (slot 0); the SE arrangements' channels all have the flag and play
the fixed program (bank waves only), the sound effects' tracks use bank waves only, and every note-on of every sequence
is on an SE arrangement slot (1, 6, 11-15), none on slot 0 (the music-sync sequences A800 load song 0 but only send
marker commands). The game itself posts sequence starts, sound-effect commands and control changes, no note-ons
(main.rel `sound.c`).

For the decompilation of the loader: it posts the PCMD copy with `ARQPostRequest` and then spins
on a flag that the ARQ callback (`0x80065AC4`) clears. Natively the copy is done at once and the
callback is delivered as a posted event, so the decompiled spin loop needs `OSYieldPoint()` (`/* port: safe point */`)
(the busy-wait rule in docs/ARCHITECTURE.md "Execution model").

Contents: PACK0 39 waves, PACK1 253, PACK2 150 (61 PCM16), PACK3 48; 490 waves, 35 loops, ~870 s.
Data quirk kept as on the console: 28 of the 35 loops store the loop history (and loop
pred_scale) of the sample *before* the loop address, so the first samples after each loop jump
are predicted from a one-sample-older history; two of them have a loop pred_scale that differs
from the loop frame's header (PACK1 w180, PACK3 w000). AX uses the stored values, like the DSP.

## Native design notes

- **Pull model**: `fzgx::port::audio::service()` (registered with `add_service` by `AXInit`/`AIInit`)
  runs the due 5 ms AX frames: with a device it keeps ~50 ms queued in the ring that the SDL3
  stream callback drains (or the null device, `--null-audio`, at every service by console time);
  headless or in virtual time one frame per 5 ms of console time. `audio::heard_out_frame()` estimates
  the output frame at the speaker (the Sofdec movie clock).
  `audio::init(headless)` may be called by the app first; otherwise `AXInit` calls it with the port
  options. `audio::run_frames(n)` and `audio::set_capture()` drive and observe it in tests/tools.
- **The sound card**: "The system's default device" opens the stream on SDL's default device, which SDL moves by
  itself when Windows' default changes or is unplugged (no code of ours). A device chosen by its name is opened by its
  SDL id (the last connected device with that name); SDL does not move such a stream, so `check_output_device` does:
  SDL's playback device events set a flag (an event watch, on whichever thread SDL posts them; it never opens
  anything), and at the end of every event pump of the game thread (the game's, the in-game menu's, the paused game's
  while its window is not in front) the check looks at the connected devices (`detail::choose_output_device`: the
  device it plays on stays while it is connected under the chosen name, else the last one with that name, else the
  default). A move opens the new stream first (SDL opens it paused), destroys the old one (after that its callback no
  longer runs: the ring keeps one reader), then starts the new one unless the sound is paused (the in-game menu, the
  window not in front); the ring keeps what was prepared (up to the latency, ~50 ms) and plays it on the new device,
  and the "heard" estimate counts what the old device asked for as played. A device that is connected but does not
  open: the default plays, and it is tried again in 2 s (three times), then at the next device event; a failed open
  keeps the old stream. The name is the identity: a device that Windows names differently when it comes back (in
  another USB port the number in its name can change) is another device and must be chosen again. Without a stream
  (headless, `--null-audio`) and for the system's default the check does nothing; the captured output
  (`--audio-out`, problem reports) never depends on the device. Every move is a session-log line
  (`audio: output device now <name> (<where>)`, docs/DIAGNOSTICS.md); tests: `audio_device_switch` (SDL's silent
  dummy driver, a test list of the connected devices, pushed device events) and `app_audio_device_follow` (a race in a
  window that is never shown, the input script's `!audio-device=gone|back`).
- **One AX frame** (`detail::ax_frame`), in the order of the command list the console's AX library
  builds (main.dol 0x8002123C): user callback (sasnd: AXART + MIX updates) -> the nine buses start
  with the de-pop ramps (accumulator -> 0, at most 20 per sample, 0x80022028) -> main L/R start with
  the previous frame's surround bus (stereo: both sides; surround: L inverted), main S with silence
  -> every running voice is rendered from its parameter block (updated in place like the DSP wrote
  it back) -> frame mixers (ADXT streams) add to the main bus -> aux A/B: the frame's aux buses go to
  the callbacks (s32, 16-bit sample scale) and come back into main L/R/S two frames later (the
  console rotates three buffers per bus, __AXProcessAux 0x80020FA4: 10 ms) -> the DSP compressor
  (threshold 0x8000, 11 attack / 10 release ramps of -0.4 dB steps; on unless AXSetCompressor(0),
  which the game never calls) -> L/R clamped -> 32 kHz stereo -> 48 kHz (16-tap windowed sinc,
  exact 2:3) -> ring / capture. DPL2 mode is approximated (matrix + aux B as rear channels).
- **Voice details like the DSP** (Dolphin's AX HLE as reference): the volume envelope is a signed
  1.15 value on the GameCube (0x8000 = -1.0) and the 16-bit registers wrap; every bus contribution
  is clamped to 16 bits before it is added.
- **mixerCtrl** layout of this AX generation (measured from MIXUpdateSettings): L 0x1, R 0x2, S 0x4,
  one main ramp bit 0x8, A L/R/ramp/S/Sramp 0x10..0x100, B 0x200..0x2000, DPL2 0x4000.
- **MIX units**: levels in 0.1 dB; volume = floor(32768 * 10^(dB/200)) with 0 dB = 0x7FFF; pan law
  round(200*log10(sqrt(1 - i/127))). AXART passes the main volume sum as 16.16 (shifted) but the
  aux sums unshifted - console behaviour, kept.
- **AXFX** runs the console library's algorithms (read from main.dol 0x80023684-0x80025D50; see the
  top of `axfx.cpp`): reverb = feedback combs (1789/1999/2333) summed, all-passes (433/149/(47|73|67))
  with a 0.3 x + damping' y low-pass, return = 0.6 mix wet + 0.6 (1 - mix) dry; the high-quality
  reverb's pre-delay is one sample (a store through the wrong register in the console code), the
  standard one delays by preDelayTime - 1; the chorus reads only 8 of its 128 filter phases (wrong
  rotate in the console code); delay lines hold ((ms - 5) * 32 + 159) / 160 frames. Invalid reverb
  parameters make Init fail like on the console. Memory comes from the AXFXSetHooks allocator (the
  game's own heap) with the console's sizes.
- **CRI streams**: ADXT_Create returns one of 16 static players (never freed: late DVD completions
  may still look at them). Reads are 64 KB DVDReadAsyncPrio requests; ADXM_ExecMain (once per game
  frame) reads, parses and decodes ahead (16K frames); the AX frame mixer resamples to 32 kHz and
  only decodes more if the FIFO runs short. Movies (Sofdec, `mwsfd.cpp`) mix their ADX stream the same way;
  the game side decodes 0.5 s ahead; the movie's clock is its audio at the speaker ("Checking movie A/V sync"). ADX loops: the byte stream wraps from the loop-end
  block to the loop-start block and the decoder drops the samples before the loop start.
  AHX = MPEG-2 LSF Layer II mono (every frame ends exactly at the next sync word); the filter bank
  uses our own pseudo-QMF prototype (59 dB reconstruction), so it is close to, not bit-equal with,
  the standard synthesis window.

## Who calls what (measured from the disc)

The game's audio stack, top to bottom:

```
main.rel unit "sound" (game: init, per-frame update, BGM / voice control)
  |-- sasnd (Sega sound driver "sasnd Ver 1.13h", game code in main.dol 0x8005C298..~0x8006A000,
  |          class "game"; sound-effect banks normal_se/PACK*.bin, 64-voice table)
  |       uses AX voices, MIX channels, AXART articulators, AXFX aux effects, AR/ARQ
  |-- CRI ADX (ADXT handles: BGM .adx, character voices .ahx via ADXT_AttachAHX)
  |       on the console: CRI's AXRNA renders ADX through AX voices + MIX; natively: stream voices
  `-- AI (AIInit only), AR (ARInit/ARAlloc/ARFree), ARQ (ARQInit; ARQPostRequest by load/font/ghost)
```

Sound init (`fn_1_9FFD8`, main.rel `sound`): `AIInit(NULL)`, `AXFXSetHooks(game alloc, game free)`,
`AXInit()`, `AXARTInit()`, `MIXInit()`, `AXRegisterCallback(fn_1_9FF58)`,
`ADXGC_SetupFileSystem?(NULL)`, `ADXM_SetupThrd(NULL)`, `ADXT_Init()`, `ADXT_EntryErrFunc(nop, 0)`,
`ARAlloc(...)`, sasnd init, two `ADXT_Create(2, work, 0x4A248)`, `ADXT_SetOutputMono(1)` when
`OSGetSoundMode()` is mono, `AXInitProfile(buf, 32)`.

AX frame callback (`fn_1_9FF58`, every 5 ms): sasnd update (`fn_80067974`),
`AXARTServiceSounds()`, `MIXUpdateSettings()`.

Per game frame (`fn_1_A0214`): `ADXM_ExecMain()`, `AXGetProfile()`.

## API surface implemented

AX: `AXInit AXQuit AXAcquireVoice AXFreeVoice AXSetVoicePriority AXRegisterCallback
AXRegisterAuxACallback AXRegisterAuxBCallback AXSetMode AXGetMode AXSetVoiceSrcType AXSetVoiceState
AXSetVoiceItdOn AXSetVoiceItdTarget AXSetVoiceAddr AXSetVoiceAdpcm AXSetVoiceSrc AXSetVoiceSrcRatio
AXSetVoiceAdpcmLoop AXInitProfile AXGetProfile` (+ the setters the SDK has that the game does not call,
for completeness: `AXSetVoiceMix AXSetVoiceType AXSetVoiceVe AXSetVoiceVeDelta AXSetVoiceLoop
AXSetVoiceLoopAddr AXSetVoiceEndAddr AXSetVoiceCurrentAddr AXSetVoiceLpf AXSetVoiceLpfCoefs`).

AXFX: `AXFXSetHooks AXFXReverbHi{Init,Shutdown,Callback} AXFXReverbStd{Init,Shutdown,Callback}
AXFXChorus{Init,Shutdown,Settings,Callback} AXFXDelay{Init,Shutdown,Settings,Callback}`.

MIX: `MIXInit MIXQuit MIXSetSoundMode MIXGetSoundMode MIXInitChannel MIXReleaseChannel MIXSetInput
MIXGetInput MIXAuxA/BPostFader MIXAuxA/BPreFader MIXSetAuxA MIXSetAuxB MIXSetPan MIXSetSPan
MIXSetFader MIXUpdateSettings`.

AXART: `AXARTInit AXARTQuit AXARTServiceSounds AXARTInitSound AXARTAddSound AXARTRemoveSound
AXARTAddArticulator AXARTInitLfo AXARTInitArt{Panning,Pitch,PitchMod,Volume,AuxAVolume,AuxBVolume,
VolumeEnv,VolumeMod} AXARTCents AXARTSet3DDistanceScale AXARTSet3DDopplerScale`.

AI: `AIInit`. AR: `ARInit ARAlloc ARFree ARGetDMAStatus ARStartDMA`. ARQ: `ARQInit ARQPostRequest
ARQSetChunkSize ARQGetChunkSize`.

CRI: `ADXT_Init ADXT_Finish ADXT_Create ADXT_Destroy ADXT_StartFname ADXT_Stop ADXT_GetStat
ADXT_Pause ADXT_GetStatPause ADXT_SetOutVol ADXT_GetOutVol ADXT_IsReadyPlayStart ADXT_EntryErrFunc
ADXT_SetOutputMono ADXT_AttachAHX ADXT_DetachAHX ADXM_SetupThrd ADXM_ShutdownThrd ADXM_ExecMain
ADXGC_SetupFileSystem`.

## Corrections to other name lists

- `0x8001A78C` is `VISetPreRetraceCallback` (not `AIRegisterDMACallback`), `0x8001A7D0` is
  `VISetPostRetraceCallback`; the game never registers an AI DMA callback.
- `0x8000EE5C` is `OSGetSaveRegion` (not `AXFXGetHooks`), `0x8000EE50` is `OSSetSaveRegion`.
- Of the 34 functions classified `cri`, only 20 are CRI. `0x8003BE1C..0x8003CE74` are a JPEG decoder,
  `0x8003D4C0` reads the console ECID, `0x8005C298..0x8005D5A4` belong to sasnd (game code; the CRI
  library ends with the AXRNA/RNARES functions at `0x8005C120`).

## Tools

- Tests: `tests/audio/test_audio` (set `FZGX_DATA` to the extracted data folder to include the streaming test).
- `sndplay [-o OUTDIR] [-q] FILE_OR_DIR...` writes WAVs and prints decode statistics (rms, high-frequency ratio, AHX
  resync gaps); `sndplay -o OUT <data folder>/files/snd/normal_se` writes one WAV per bank wave (`PACKn_wNNN.wav`,
  loops in a `smpl` chunk).
- Identification of library functions: `python -I tools/decomp/showfn.py <dtk out> <sym>`, and the string literals
  per function (CRI functions name themselves in error strings).
