# Changelog

## Unreleased

- **More VR controllers:** buttons and stick for the Valve Index, Windows Mixed Reality and HP Reverb
  G2 controllers (untested) and the HTC Vive wands (tested). Vive trackpad: `stick` mode (like a
  thumbstick, default) or `circle` mode (circle the thumb to turn; clicks are a d-pad: centre = swap
  inner/outer, up = push, down = pull, left/right and diagonals assignable). New settings tab "Vive".
- Controller buttons can be set to **swap** (turns drive the other knob of a concentric pair while
  the grip is held).
- Button settings are named by role ("Upper button", "Lower button"; `xr_left_upper` etc., the old
  `xr_left_y` / `xr_right_b` keys still load); the hand pages show the detected controller's button names.
- **Eye tracking** (VR, Windows; untested in a headset so far): with a headset that tracks the eyes
  (OpenXR `XR_EXT_eye_gaze_interaction`), the gaze follows your eyes instead of the head. Smoothed with
  a 1€ filter; blinks keep the last eye direction; without eye gaze the head direction as before.
  Settings > Gaze: Eye tracking, eye smoothing, eye speed response, blink hold. Diagnostics snapshots
  record the eye gaze direction (`gaze` line) for `obj8dump --snapshot`.
- `extras/knobster/`: a KnobXP mode for the Sim Innovations Knobster that sends VRKnob's commands (untested).
- README: Support section (GitHub Sponsors); tested with X-Plane 12.4.4.

## 1.1.0 (2026-11-29)

**VR controllers.** VRKnob now knows where each VR controller points (Windows, OpenXR; tested with Meta
Quest Touch controllers through Virtual Desktop).

- **Point and turn:** each hand works the control it points at, while your gaze keeps working with
  your joystick encoders. Gaze and both hands can work different controls at the same time; each has
  its own lock.
- **Hold the grip** and that controller's thumbstick and buttons work VRKnob instead of X-Plane:
  thumbstick right/left = cw/ccw (the further you push, the faster), up/down = inner knob, B/Y =
  button 1, A/X = button 2, stick click = button 3, trigger = button 4. Without the grip everything
  stays X-Plane's (click, teleport, turn, menus). No X-Plane joystick bindings needed.
- **Grip lock:** letting go of the grip ends the lock (`hold`, default: no timeout while the grip is
  held; `release`: normal timeout; `off`). The controllers have their own lock timeout.
- **Vibration:** a short buzz on lock and a detent-like tick on every step (switchable, strength and
  length adjustable).
- **Laser** from the controller to the control while the grip is held; optional crosses; colours per
  hand.
- **Touch mode:** reach out and touch the knob with the tip of the controller instead of pointing.
- **Settings:** new tabs **VR**, **Left hand** and **Right hand** (button mapping, what each stick
  direction turns, stick response: invert, deadzone, speed, expo).
- How it works: VRKnob ships its own OpenXR API layer (`VRKnob/openxr/VRKnob_xr.dll`). The plugin
  enables it for X-Plane only when X-Plane starts (no registry, no installer; other VR apps are not
  affected). **Settings > VR > OpenXR layer** switches it off.
- Other controller types (Index, Vive, WMR) point, touch and lock; their buttons aren't read yet.

**Other changes**
- Gaze cross colour is a setting (`cross_color`).
- The info window is off by default (**Settings > Display**).
- The **Plugins > VRKnob** menu no longer lists the developer tools (encoder trace, head probe). The
  axis "Learn" buttons are in the settings window (**Axis** tab); all commands still exist.
- New setting **Verbose VR log** for bug reports.

**Updating from 1.0.x:** copy the `VRKnob` folder over the old one (including the new `openxr/`
folder). Your `settings.json` keeps your values; new settings start with their defaults.

## 1.0.2 (2026-11-20)

**Profiles know which aircraft they belong to.** Two aircraft can have the same `.acf` file name.

- Every profile records its aircraft (`"aircraft": { "studio", "author", "name" }` from the `.acf`).
  A profile is used only when studio and author match; profiles for another aircraft are skipped.
- A second aircraft with the same `.acf` name gets its own file, e.g. `profiles/a321 (Other Studio).json`.
- **Plugins > VRKnob** shows the loaded profile; `Log.txt` shows the aircraft's studio and author.
- The community profiles (Cessna 172 SP, Zibo 737-800, ToLiss A321) carry their aircraft.

## 1.0.1 (2026-11-20)

First release: look-and-turn gaze targeting with locks, encoder handling (debounce, acceleration,
auto-repeat), joystick axis input, moving parts, highlight and cross, settings window, control editor
and control list, added controls for plugin-driven cockpits (ToLiss), diagnostics snapshot, community
profiles for the Cessna 172 SP, Zibo 737-800 and ToLiss A321.
