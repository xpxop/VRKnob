# VRKnob

**Look at a cockpit knob and turn it: with the encoder on your joystick, or with your VR controller's
thumbstick.** VRKnob is a plugin for X-Plane 12 that makes turning knobs in VR quick and comfortable.
You look at a knob, switch or button, and the encoders and buttons on your joystick, throttle or
button box drive it. Or point at it with a VR controller, hold the grip, and use its thumbstick and
buttons. Once you turn, VRKnob locks onto that control until you stop for a moment, so you can look
elsewhere while turning.

- Works with any aircraft that has clickable 3D cockpit controls. It reads the aircraft's own
  manipulators, so no per-aircraft setup is needed.
- Optional per-aircraft profiles fix the details: swap inner/outer knobs, invert, step sizes, custom
  commands, controls to ignore. Edit them in the sim with the VR laser or the mouse.
- VR controllers (Windows): point at a knob, hold the grip, and turn it with the thumbstick (Vive
  wands: circle your thumb on the trackpad); the controller ticks like a detent. Each hand and your
  gaze can work different controls at once.
- Eye tracking (Windows, headsets with OpenXR eye gaze): the gaze follows your eyes, not just your head.
- Works in VR and on the desktop (there the view direction takes the place of the head).

## Requirements

- X-Plane 12 (tested with 12.4.3 and 12.4.4, Vulkan), Windows or Linux x64.
- Something that sends button presses when turned: encoders on a joystick, throttle or button box
  (a joystick axis also works), and/or VR controllers.
- VR controllers and eye tracking: Windows and an OpenXR runtime. Tested with Meta Quest Touch
  controllers through Virtual Desktop, and with a Pimax headset (eye tracking) and HTC Vive wands
  through SteamVR. Valve Index, Windows Mixed Reality and HP Reverb G2 controllers are supported
  but **untested**.

## Installation

1. Unzip and copy the `VRKnob` folder to `X-Plane 12/Resources/plugins/`. Keep its subfolders
   together: `openxr/` holds VRKnob's OpenXR layer for the VR controllers.
2. Start X-Plane. **Plugins > VRKnob** appears; the bottom line of that menu shows the version.

**Updating:** copy the new `VRKnob` folder over the old one. Your settings (`settings.json`) and your
own profiles (`profiles/<aircraft>.json`) are not part of the download and stay as they are. New
settings start with their defaults; settings you already have keep your values
(`settings.defaults.json` lists every setting with its default). What changed: `CHANGELOG.md`.

## First steps

In **Settings > Joystick**, bind your encoders and buttons to the VRKnob commands:

| Command | What it does |
| --- | --- |
| `vrknob/cw`, `vrknob/ccw` | turn the looked-at control (outer knob of a double knob) |
| `vrknob/cw2`, `vrknob/ccw2` | inner knob of a double knob |
| `vrknob/push` (btn 1), `vrknob/pull` (btn 2), `vrknob/push_left` (btn 3), `vrknob/push_right` (btn 4) | buttons, held like a mouse click (push a knob, flip a switch, …) |
| `vrknob/toggle` | gaze targeting on/off |
| `vrknob/hold` | hold to target (only in push-to-lock mode) |
| `vrknob/mode_toggle` | switch between "always on" and "push-to-lock" |
| `vrknob/edit` | edit the looked-at control |
| `vrknob/edit_all` | list of all controls of this aircraft |
| `vrknob/add_control` | add a control where you look (buttons the aircraft handles in its own plugin) |
| `vrknob/settings` | settings window |
| `vrknob/reload` | re-read settings and profile |
| `vrknob/snapshot` | write a diagnostics snapshot for a bug report |

Then look at a knob: a light blue highlight shows what VRKnob would drive, and a small green cross
shows where you look. Turn your encoder. An info window with the control's name, values and the lock
countdown can be switched on in **Settings > Display**.

### VR controllers

VRKnob knows where each VR controller points (Windows; its own OpenXR layer in `VRKnob/openxr/`,
loaded by the plugin for X-Plane only; **Settings > VR > OpenXR layer** switches it off). Each hand
works the control it points at, while your gaze keeps working with your joystick encoders.

**Hold the grip**, and that controller's buttons and thumbstick work VRKnob instead of X-Plane:

| Grip held | Touch | HP Reverb G2 (untested) | Valve Index (untested) | WMR (untested) | HTC Vive wand |
| --- | --- | --- | --- | --- | --- |
| turn the knob cw / ccw | stick right / left | stick right / left | stick right / left | stick right / left | circle the thumb on the trackpad |
| turn the inner knob (cw2 / ccw2) | stick up / down | stick up / down | stick up / down | stick up / down | trackpad centre click, then circle |
| push (btn 1) | B / Y | B / Y | B | menu | trackpad click up |
| pull (btn 2) | A / X | A / X | A | trackpad click | trackpad click down, menu |
| push_left (btn 3) | stick click | stick click | stick click | stick click | trackpad click left |
| push_right (btn 4) | trigger | trigger | trigger | trigger | trackpad click right, trigger |

Sticks: the further you push, the faster the knob turns.

The Index's grip needs a real squeeze (force sensor), so holding the controller loosely doesn't count.
Any button can also be set to **swap**: while the grip stays held, that hand's turns drive the other
knob of a concentric pair (outer ↔ inner).

**HTC Vive wand trackpad** (Settings > Vive):
- `circle` (default): run your thumb around the pad like a scroll wheel, one step every 20°
  (adjustable). Clicks are a d-pad by where your thumb is: **centre = swap inner/outer knob, up = push
  (btn 1), down = pull (btn 2), left = push_left (btn 3), right = push_right (btn 4)**; with an 8-way
  d-pad the diagonals can be assigned too. The swap lasts until you let go of the grip.
- `stick`: the trackpad works like a thumbstick: thumb right of the centre = cw, further out =
  faster, up/down = inner knob; lift the thumb to stop. Clicking the pad = push (btn 1).

- **Without the grip, everything is X-Plane's** as usual: click, teleport, turn, menus.
- A press that starts with the grip held stays VRKnob's until you let go of it, and the other way round.
- While **Controller buttons** is on for a hand, X-Plane doesn't see that hand's grip (no grabbing
  with it).
- **Letting go of the grip ends the lock** (Settings > VR > Grip lock: `hold` = no timeout while the
  grip is held, the default; `release` = normal timeout, release unlocks; `off` = timeout only).
- **Vibration:** a short buzz when a controller locks a control, a tick on every step.
- **Laser:** while the grip is held, a laser shows what that controller works on (crosses optional).
- **Touch mode** (Settings > VR > Controller targeting mode: `touch`): reach out and touch the knob
  with the tip of the controller instead of pointing at it.
- **Settings > Left hand / Right hand:** the button mapping (by role: upper / lower button, stick
  click, trigger; the window shows the detected controller's button names), what each stick direction
  turns, and its response (invert, deadzone, speed, expo), and the laser colour. The controllers'
  highlights are on the **Highlight** tab.
- Tested with Meta Touch controllers through Virtual Desktop (which reports Quest controllers as Touch)
  and HTC Vive wands through SteamVR. **Untested:** Valve Index, WMR and HP Reverb G2 (their buttons
  follow the OpenXR specification; reports welcome). Other controllers (Vive Cosmos/Focus, Pico, …) work through
  whichever of these the runtime presents them as; any controller points, touches and locks.

### Eye tracking

With a headset that tracks your eyes, the gaze follows **your eyes** instead of the centre of your view:
look at a knob without turning your head, and turn. VRKnob asks the OpenXR runtime for eye gaze
(`XR_EXT_eye_gaze_interaction`) through its OpenXR layer (Windows), and falls back to the head
direction when the headset has no eye tracking or loses your eyes for longer than a blink.

- **Settings > Gaze > Eye tracking** switches it off (asking the runtime happens at X-Plane start;
  switching it off works at once).
- **eye smoothing** and **eye speed response** tune the filter (1€ filter): steadier on a knob versus
  less lag when your eyes jump. **blink hold** keeps the last eye direction during a blink.
- Virtual Desktop: eye tracking must be enabled in Virtual Desktop and the headset (e.g. Quest Pro:
  "Forward tracking data to PC").
- The gaze cross then follows your eyes; switch it off (**Settings > Display > Gaze cross**) if it
  distracts you. The highlight shows what you look at.

Everything else is in the **Plugins > VRKnob** menu and the settings window: the highlight (tab
**Highlight**: style — ring, brackets, dashed, dither, halo, light dot, dotted shell, mesh, shell —,
colours, ring size relative to the control or one absolute diameter, line width, the glow and
flashlight switches; one global look, or an own look for the gaze and each controller), lock timeout, gaze cone, encoder acceleration, joystick axis instead of an encoder.

### Knobster (Sim Innovations)

The Knobster works through Sim Innovations' KnobXP plugin, not as a joystick. A KnobXP mode that
sends VRKnob's commands is in `extras/knobster/` (untested so far; setup in its README).

## Profiles

A profile changes how VRKnob treats single controls of one aircraft. The easiest way to make one is
in the sim:
- **Edit looked-at control...**: inputs, invert, swap inner/outer knob, step sizes, ignore, group, what may target it
  (gaze, hands) and how large its response area is.
- **Edit all controls for this aircraft...**: all controls by name or grouped by panel
  ("Pedestal | Captain | FMC1"), with search and gaze/hands switches. With **gaze:
  only selected controls** the gaze picks just the controls you switch on, which helps with eye tracking.
- **Add control where I look...**: for buttons the aircraft handles in its own plugin, without a
  clickable 3D part VRKnob could find (e.g. the ToLiss Airbus pushbuttons). It adds a target where you
  look, and you bind it to the aircraft's command.

Changes apply at once and are saved to `profiles/<aircraft>.json`. A profile records which aircraft it
is for (studio and author from the `.acf`), so another aircraft with the same `.acf` file name doesn't
pick it up; that one gets its own file. VRKnob ships community profiles
(`profiles/community/`, used when you have no own profile) for the Laminar Cessna 172 SP, the
Zibo 737-800 and the ToLiss A321. The full format is described in `profiles/README.md`. Made a good profile? Please
share it; see `profiles/community/README.md`.

## Troubleshooting

VRKnob writes to `X-Plane 12/Log.txt`; every line starts with `VRKnob:`. When reporting a problem,
include that file and say which aircraft, which control and what you did.

If a control doesn't react to your gaze, look at it and run **Plugins > VRKnob > Write diagnostics
snapshot** (`vrknob/snapshot`). It writes `diagnostics/<aircraft>_<time>.txt` in the plugin folder with
your head pose and the aircraft's dataref values. Attach that file too.

## Building from source

C++20, CMake ≥ 3.28, Ninja, clang 20. Windows is cross-built on Linux with clang-cl and
[xwin](https://github.com/Jake-Shadle/xwin). The X-Plane SDK (4.0 or later) goes into `XPSDK430/SDK`.

```bash
./build.sh all       # Linux debug + unit tests, Linux and Windows release into dist/VRKnob/
./build.sh release   # the above, then dist/VRKnob-<version>.zip
```

Developer notes are in `CLAUDE.md` and `project_plan.md`.

## Support

VRKnob is free, made by one person in their spare time. If it makes your VR flying better, you can
support it through [GitHub Sponsors](https://github.com/sponsors/xpxop). Bug reports and community
profiles help just as much.

## Licence

Copyright (c) 2026 xpxop. MIT, see `LICENSE`. Contributions, including community profiles, are accepted under the same licence.

The licence covers the code, not the name: please don't publish modified versions as "VRKnob", so
users can tell them apart from this project.

## Third-party software

VRKnob uses [nlohmann/json](https://github.com/nlohmann/json) (MIT licence) and the OpenXR SDK
headers (Khronos, Apache-2.0/MIT); see `THIRD_PARTY_NOTICES.txt`.
