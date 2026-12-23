# Changelog

## 1.4.0 (2026-12-23)

**Choose what responds to the gaze and to the hands, with larger response areas.**

- **Gaze and hands on/off per control** (control list and the control editor's new **Targeting** page),
  also for whole groups. A control that is off is transparent: you aim through it.
- **Only selected controls** (per aircraft, button in the control list): the gaze picks only the
  controls you switched on. The VR controllers aren't affected.
- **Gaze size / hand size** per control (1 to 5 times its size): easier to hit, e.g. with eye
  tracking. Looking straight at another active control still picks that one. While the Targeting page
  is open, a dashed ring shows the area.
- In the control list, **gaze** and **hands** switches replace **ignore**; "ignore" in existing
  profiles still means off for both.
- Nothing changes until you use the new options. If you might go back to an older version, back up
  `profiles/` first: older versions don't know the new per-control options.

## 1.3.0 (2026-12-12)

**More highlight styles, glow and flashlight, an own look per source.**

- **Highlight styles:** besides `ring`, `mesh` and `shell` now `brackets` (the ring's corners),
  `dashed`, `dither` (checkerboard ring), `halo` (glowing light dots, or one glow on the control),
  `light_dot` (one faint, flat light over the control) and `dotted_shell` (small light dots over the
  control's surface that follow it when it moves).
- **Glow** (switch, any line or shell style): the highlight also lights itself, glowing at night.
- **Flashlight** (switch, any style): a small light shines on the control; shows at night.
- **Ring size and width:** relative to the control (gap as a fraction of its radius, with a minimum
  in mm; a negative gap makes the ring smaller than the control) or one absolute diameter in mm for
  every control; line width in mm (the same for every control), locked width factor. Rings can now
  be as small as 3 mm.
- **Own highlight per source:** the gaze and each controller can use the global look or their own
  (style, colours, sizes). New settings tab **Highlight** with all highlight settings; the
  controller highlight switches moved there from the hand tabs. Your settings keep working.
- The settings window is a little wider; settings that don't apply right now are greyed out. Colour
  opacity rows say "darkens only" (X-Plane 12 can't draw plugin objects see-through).
- Changing a highlight or colour setting rebuilds only the overlays: a locked control stays locked.
  Only the gaze scene settings (scene radius, moving parts, control radii, concentric primary)
  rebuild the cockpit.

## 1.2.0 (2026-12-02)

**Eye tracking and more VR controllers.**

- **Eye tracking** (VR, Windows): with a headset that tracks your eyes (OpenXR
  `XR_EXT_eye_gaze_interaction`; tested with a Pimax headset through SteamVR), the gaze follows your
  eyes instead of the centre of your view. Smoothed with a 1€ filter; a blink keeps the last eye
  direction; without eye tracking the head direction as before. Settings > Gaze: Eye tracking, eye
  smoothing, eye speed response, blink hold. Diagnostics snapshots record the eye direction.
- **HTC Vive wands** (tested, SteamVR): hold the grip and **circle your thumb on the trackpad** to turn
  the knob. Trackpad clicks are a d-pad by where your thumb is: centre = swap inner/outer knob, up =
  push (btn 1), down = pull (btn 2), left = push_left (btn 3), right = push_right (btn 4); an 8-way
  d-pad adds the diagonals. The menu button is pull, the trigger push_right. Or switch the trackpad to
  `stick` mode (it works like a thumbstick). New settings tab "Vive".
- **Valve Index, Windows Mixed Reality and HP Reverb G2 controllers** (**untested**): buttons and stick
  like the Touch controllers (Index: B / A; WMR: menu / trackpad click). The Index grip needs a real
  squeeze.
- Any controller button can be set to **swap**: while the grip stays held, that hand's turns drive the
  other knob of a concentric pair.
- Controller button settings are named by role ("Upper button", "Lower button"), and the hand pages
  show the detected controller's button names. Your 1.1.0 settings keep working.
- Consistent button names everywhere: push (btn 1), pull (btn 2), push_left (btn 3), push_right (btn 4).
- `extras/knobster/`: a KnobXP mode for the Sim Innovations Knobster that sends VRKnob's commands
  (**untested**).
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
