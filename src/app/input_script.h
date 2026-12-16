// Scripted controller input for development runs (ProjectZero --input FILE): headless bring-up and
// regression scenarios. Each line "FRAME [P2:]BUTTON ... [stick X Y] [cstick X Y]" holds the listed buttons and
// the control stick / C stick position (-128..127, y up) on
// controller 1 (or 2..4 with the P<n>: prefix on the first button) from presented frame FRAME on,
// until the next line for that controller; a line with only a frame number releases everything.
// Buttons: A B X Y Z L R START UP DOWN LEFT RIGHT; BUTTON:ON/PERIOD presses it only ON frames out of every
// PERIOD (counted from the line's frame; e.g. A:1/3 for a third of the throttle). "trig L R" (0..255 each) sets the
// analog L and R triggers' travel of the line (else L / R give 255 with their button and 0 without it): a problem
// report's input.txt keeps a gamepad's half-pressed analog triggers so (0.8.0; the digital L / R bit stays the word
// L / R, at the end of the travel; a pulsed L / R, L:ON/PERIOD, still gives 255 on its on frames). The trig and
// stick values are the controller's before the origin the game took at its controller reset (PADReset), and a
// replay starts from origin 0: a gamepad whose trigger or stick rests away from 0 plays back only approximately.
// A word "!name" runs the
// development command `name` at that frame (see main.cpp; a line with only commands leaves the controllers as
// they are). '#' starts a comment. Lines apply in file order, so keep the frames ascending: a line whose frame is
// lower than an earlier line's waits for that frame (input_script_load warns; e.g. "8300 A", "8310", "8300 P2:A"
// presses player 2's A only at frame 8310, together with whatever line 8310 of controller 2 sets).
// Game events: a word "!wait-EVENT" makes its line wait for EVENT (the wait handler below; main.cpp asks
// dev_commands.c dev_wait_event: "race", "countdown", "finish", "out", "scene=NAME", "at=LAP-DISTANCE", "finish=N" /
// "out=N" for player N, "finish-all", "EVENT1|EVENT2" for either, ...). The
// line's frame is the frame at which the script expects the event: from the frame after the line before it was applied
// the event is checked every frame, and when it happens - earlier or later than expected - the line applies and every
// later line moves by the difference, so the frames after a wait count from the event (a script stays in step with the
// game when a race ends sooner or later, e.g. after a change of the physics). Each wait prints "[frame F] script: EVENT
// (expected at frame E: +D)". The word "!end" ends the run at its line ("[frame F] script: end", then the program ends
// as at --frames N, which stays the limit); when the run reaches --frames before that, "script: not finished: ..."
// names the line it stopped at (input_script_report_unfinished).
// A setting for the whole run: "0 !boot-logo-hold=N" (only on a line of frame 0; read when the script loads) holds the
// start-up logo N more retraces after the game's own logo frames, as --boot-logo-hold N does (boot_logo_hold.h). A
// problem report's input.txt starts with it (the hold of its session, 40 in a player's real-time run), so that its
// frames meet the game at the same moments when it is played again (a scripted run holds 0 otherwise).
#pragma once

#include <functional>
#include <string>

namespace fzgx::app {

// Reads the script; false (message on stderr) if it cannot be read or parsed.
bool input_script_load(const std::string& path);
// Development commands ("!name" words): the handler runs `name`; while loading, it is asked with "name?" and
// returns whether it knows the command. Set it before input_script_load.
void input_script_set_command_handler(std::function<bool(const std::string&)> handler);
// A further development command "!name" that runs `fn` (asked before the handler above; e.g. "!report" of the
// problem reports, diag.h). Register it before input_script_load.
void input_script_add_command(const std::string& name, std::function<void()> fn);
// Applies the script entries due at presented frame `frame` (call once per frame).
void input_script_frame(long frame);
// The game events of "!wait-EVENT" words: `handler(event, poll)` is asked with poll 0 while the script loads (does
// EVENT exist?), with 1 on the first frame of a wait and 2 on the frames after it (has EVENT happened?). Set it before
// input_script_load.
void input_script_set_wait_handler(std::function<bool(const std::string& event, int poll)> handler);
// Whether the script's "!end" ran (main.cpp then ends the run with this frame).
bool input_script_ended();
// The script's "!boot-logo-hold=N" (the last one if there are several), -1 when it has none or no script was loaded.
long input_script_boot_logo_hold();
// At the last frame of a run whose script has an "!end" that did not run yet (or that still waits for an event):
// prints "script: not finished at frame F: waiting for EVENT (line N, expected at frame E)" or "...: next line N
// (frame E)"; nothing otherwise.
void input_script_report_unfinished(long frame);
// Holds `buttons` (PAD_BUTTON_* bits) on controller `port` (0-based) on top of what the script sets, until the next
// call (0: none; development commands, main.cpp "!autopilot").
void input_script_set_extra(int port, unsigned buttons);
// Sets controller `port` exactly as a script line "FRAME [P<port+1>:]<buttons> stick X Y" would at this frame (until
// the next one; main.cpp "!pilot", which records its drive as such lines).
void input_script_set(int port, unsigned buttons, int stick_x, int stick_y);
// Gives controller `port` back to the script's own last line for it (its buttons, stick and pulses) after
// input_script_set (main.cpp "!pilot-resume": the pilot's last stick would otherwise stay until the next line).
void input_script_resume(int port);

}  // namespace fzgx::app
