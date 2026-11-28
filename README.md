# VRKnob

**Look at a cockpit control, turn the knob on your joystick.** VRKnob is a plugin for X-Plane 12 that
lets you work the cockpit in VR without reaching for the VR controllers. You look at a knob, switch or
button, and the encoders and buttons on your joystick, throttle or button box drive it. Once you turn,
VRKnob locks onto that control until you stop for a moment, so you can look elsewhere while turning.

- Works with any aircraft that has clickable 3D cockpit controls. It reads the aircraft's own
  manipulators, so no per-aircraft setup is needed.
- Optional per-aircraft profiles fix the details: swap inner/outer knobs, invert, step sizes, custom
  commands, controls to ignore. Edit them in the sim with the VR laser or the mouse.
- Works in VR and on the desktop (there the view direction takes the place of the head).

## Requirements

- X-Plane 12 (tested with 12.4.3, Vulkan), Windows or Linux x64.
- Something that sends button presses when turned: encoders on a joystick, throttle or button box
  (a joystick axis also works).

## Installation

1. Unzip and copy the `VRKnob` folder to `X-Plane 12/Resources/plugins/`.
2. Start X-Plane. **Plugins > VRKnob** appears; the bottom line of that menu shows the version.

**Updating:** copy the new `VRKnob` folder over the old one. Your settings (`settings.json`) and your
own profiles (`profiles/<aircraft>.json`) are not part of the download and stay as they are.

## First steps

In **Settings > Joystick**, bind your encoders and buttons to the VRKnob commands:

| Command | What it does |
| --- | --- |
| `vrknob/cw`, `vrknob/ccw` | turn the looked-at control (outer knob of a double knob) |
| `vrknob/cw2`, `vrknob/ccw2` | inner knob of a double knob |
| `vrknob/push`, `vrknob/pull`, `vrknob/push_left`, `vrknob/push_right` | buttons, held like a mouse click (push a knob, flip a switch, …) |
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
shows where you look. Turn your encoder.

### VR controllers

X-Plane lets you reassign every button and axis of the VR controllers, so the controllers can drive
VRKnob too: you look at a control and turn it with the thumbstick instead of twisting your wrist.
In **Settings > Joystick**, for the controller you want to use:
- **Buttons** → `vrknob/push`, `vrknob/pull`, `vrknob/push_left`, `vrknob/push_right` (or `vrknob/toggle`).
- **Thumbstick**, either way:
  - as an axis: **Plugins > VRKnob > Learn axis for cw/ccw** (or **cw2/ccw2**), then move the stick
    left and right. The further you push it, the faster the control turns.
  - or assign the axis to commands in X-Plane's axis settings: `vrknob/cw` / `vrknob/ccw` (one step
    per command).

Buttons and axes you move to VRKnob no longer do their X-Plane job (click, teleport, turn), so pick
ones you don't need.

**Pointing with the controllers** (test version, branch `openxr`, Windows): VRKnob also knows where
each controller's laser points (its own OpenXR layer in `VRKnob/openxr/`, loaded by the plugin for
X-Plane only). Each hand works the control under its laser, while your gaze keeps working with
the normal commands.

**Hold the grip** and that controller's buttons and thumbstick work VRKnob instead of X-Plane:
- thumbstick left/right: turn (ccw/cw), up/down: the inner knob (cw2/ccw2); the further you push,
  the faster;
- B / Y: button 1 (push), A / X: button 2 (pull), stick click: button 3, trigger: button 4.

Without the grip, everything is X-Plane's as usual. A press started with the grip held stays
VRKnob's until you let go of it. While "Controller buttons" is on for a hand, X-Plane doesn't see that
hand's grip (no grabbing with it). The controller vibrates when it locks a control and ticks on every
step. Change the mapping in **Settings > Left hand / Right hand**; vibration in **Settings > VR**.

**Touch mode** (**Settings > VR > Controller targeting mode**: touch): instead of pointing, reach out
and touch the control with the tip of the controller.

You can also bind X-Plane buttons or axes to the hands' commands:
- `vrknob/left/cw`, `vrknob/left/ccw`, `vrknob/left/cw2`, `vrknob/left/ccw2`, `vrknob/left/push`,
  `vrknob/left/pull`, `vrknob/left/push_left`, `vrknob/left/push_right`, and the same with `right`.
- Thumbstick as an axis: **Plugins > VRKnob > VR controllers > Learn left/right thumbstick axis …**.
  Deadzone, speed and expo: **Settings > Left hand / Right hand**.
- Each hand locks its control like the gaze does: once you turn, it stays on that control until the
  lock timeout, even if the laser moves away.
- **Settings > VR**: controller targeting on/off, an optional cross at each laser's tip.
  **Settings > Left hand / Right hand**: highlight of that hand's control (off by default), colour of
  its cross and laser (light blue), VRKnob's own laser (off by default), the thumbstick axes.

Everything else is in the **Plugins > VRKnob** menu and the settings window: highlight colours and
size, lock timeout, gaze cone, encoder acceleration, joystick axis instead of an encoder.

## Profiles

A profile changes how VRKnob treats single controls of one aircraft. The easiest way to make one is
in the sim:
- **Edit looked-at control...**: inputs, invert, swap inner/outer knob, step sizes, ignore, group.
- **Edit all controls for this aircraft...**: all controls by name or grouped by panel
  ("Pedestal | Captain | FMC1"), with search and ignore/activate all.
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

## Licence

MIT, see `LICENSE`. Contributions, including community profiles, are accepted under the same licence.

## Third-party software

VRKnob uses [nlohmann/json](https://github.com/nlohmann/json) (MIT licence); see
`THIRD_PARTY_NOTICES.txt`.
