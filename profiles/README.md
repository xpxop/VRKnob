# VRKnob per-aircraft profiles

A profile changes how VRKnob treats individual controls of one aircraft. File name = the
aircraft's `.acf` file name without extension, e.g. `Cessna_172SP.json` for `Cessna_172SP.acf`.
Edit, then use **Plugins > VRKnob > Reload settings and profile** (command `vrknob/reload`).

**Where profiles live:**
- `profiles/<aircraft>.json`: **your own** profile. The editors write here; VRKnob updates never
  ship files into this folder, so your edits survive an update.
- `profiles/community/<aircraft>.json`: profiles **shipped with VRKnob** (replaced by every update).
  Used only when you have no own profile for that aircraft. Your first edit in the sim starts your own
  file as a copy of the community profile; from then on yours is used. To go back to the community
  profile, delete (or rename) your own file and reload.
- The log and the greyed-out **Profile:** line in **Plugins > VRKnob** say which one was loaded:
  `profile community/b738_4k.json: loaded` or `profile b738_4k.json: loaded`.

**Same `.acf` name, different aircraft:** two developers may both ship an `a321.acf`. Every profile
therefore names its aircraft, taken from the `.acf` (`acf/_studio`, `acf/_author`, `acf/_name`):
```json
  "aircraft": { "studio": "ToLiss", "author": "Gliding Kiwi", "name": "ToLiSs A321 Hi Def" },
```
- VRKnob uses a profile only when **studio and author** match the loaded aircraft (case doesn't
  matter; `name` is only for people reading the file, so an aircraft update that renames it does no
  harm). Profiles for another aircraft are skipped, and the log says so.
- The editors write `aircraft` for you. A second aircraft with the same `.acf` name gets its own file
  `<aircraft> (<studio>).json`, e.g. `a321 (Other Studio).json`, next to `a321.json`.
- Profiles from VRKnob 1.0.1 and earlier have no `aircraft`. They're used for any aircraft with that
  file name, as before, and get `aircraft` on the next save in the sim. When you write a profile by
  hand, copy the `aircraft` line from the template.
- Made a good profile for an aircraft? See `community/README.md` for how to share it.

**Templates:** every time an aircraft loads, VRKnob writes `profiles/templates/<aircraft>.json`
listing all its controls: label, `match` signature, parts and, under `"_defaults"`, what each of the
8 inputs (`cw`, `ccw`, `cw2`, `ccw2`, `push`, `pull`, `push_left`, `push_right`) does by default.
Copy an entry into `profiles/<aircraft>.json`, take over the `_defaults` lines you want to change as
real keys and edit them; inputs you don't list keep their default. `"default"` with a `_<input>_note`
marks behaviour a binding can't express exactly (detent stops, push-and-release values). The
template itself is a valid profile that changes nothing, and it carries the aircraft's `aircraft`
line.

**Community profiles shipped with VRKnob** (`profiles/community/`):
- `Cessna_172SP.json` (Laminar C172): push flips the rocker switches; one ignored hotspot.
- `a321.json` / `a321_StdDef.json` (ToLiss A321): keeps the knobs targetable in VR (`dataref_values`),
  makes the panels block the gaze (`static_datarefs`),
  FCU knobs turn with the X-Plane autopilot commands and push/pull with the ToLiss commands, baro in
  0.01 inHg steps, ND range/mode and ADIRS one position per click. Pushbuttons: add them yourself (see
  "Added controls").
- `b738_4k.json` (Zibo 737-800; copy it to `b738.json` for `b738.acf`): on concentric knobs whose
  outer ring is a selector, `"swap": true` moves the value you turn often to `cw`/`ccw` and the
  selector to `cw2`/`ccw2`. That applies to MCP heading (bank angle on `cw2`), Capt/FO baro (IN/HPA
  on `cw2`) and Capt/FO minimums (RADIO/BARO on `cw2`). It also ignores the two grab handles.

**Control editor (in the sim):** look at a control and press a button bound to `vrknob/edit`
(or **Plugins > VRKnob > Edit looked-at control...**, which takes the control you looked at last).
The editor window works with the VR controller laser and the mouse; the edited control stays in
focus and highlighted while it is open, so you can try every change with your encoders at once.
- **Inputs:** the 8 inputs. `<` `>` step through: default (shown with what the model does), none,
  every action the model offers for this control (its commands in both directions, dataref steps,
  toggles), and commands you typed. `default` resets the input. **type command** + keyboard sets
  the selected input (`>` marker) to any X-Plane command (checked before it is accepted).
- **Options:** ignore, invert, swap, step, step2, detent steps, axis max steps/s.
- **Encoder:** per-control encoder overrides ("global (…)" = not overridden).
- **Targeting:** respond to the gaze (head or eyes) and to the hands (VR controllers) on/off, and the
  size of the response area for each (1 to 5 times the control's size). While this page is open, a
  dashed ring around the control shows the area that picks it (the gaze's, or the hands' after you
  clicked a hands row).
- **undo changes** returns to the state when the editor opened, **remove entry** to the model's
  defaults.

**All controls:** **Plugins > VRKnob > Edit all controls for this aircraft...** (command
`vrknob/edit_all`) lists every control the plugin found, sorted by name, 16 per page. Scroll with
**up/down/page up/page down** or the mouse wheel; the tabs filter to **Visible** (not hidden right
now), **Customized** (has a profile entry), **Off** (responds to
neither the gaze nor the hands), **Groups** (below) or **Gaze on** (responds to the gaze); **search** filters by name as you type
(keyboard; Enter = done, Esc = clear). Per row, from the left:
- **reset** (only on customized controls): back to the model's defaults (removes the entry);
- **edit**: opens the control editor for it (the control is highlighted in the cockpit, so it is
  also a way to find a control);
- **gaze on / off**, **hands on / off**: whether the gaze and the VR controllers can pick it;
- the name (blue = customized, "(hidden)" = currently hidden by the aircraft).

**Groups** tab: the controls grouped by panel, with headers "Area | Side | Name" (e.g.
"Pedestal | Captain | FMC1 (73)"), computed automatically for every aircraft:
- panel = controls close together with the same visible object behind them (most aircraft authors
  model panels and instruments as separate objects);
- area = Overhead / Glareshield / Main panel / Pedestal / Side, from the direction the panel surface
  faces; side = Captain / Centre / F/O; name = common words of the labels, else a shared command
  name (FMC1, Autopilot), else the object's file name.

Per header: **open/close**, **rename** (keyboard; Enter = save, Esc = cancel; an empty name restores
the automatic one), **gaze n/m** and **hands n/m** (how many of the group respond): switches them all
on, or off if all are on already (more than 20 controls: second click confirms). A search opens every group with a match. The automatic names are not always good
("738_cockpit_pdstl"): rename them. Renames are stored at the profile's root, by automatic title:

```json
"group_names": { "Pedestal | Captain | FMC1": "CDU left" }
```

To move a single control into another group, use the control editor (Options > Group, cycles through
the groups; "default" = automatic); it is stored as `"group"` in the control's entry.

**gaze n/m** and **hands n/m** in the top line do the same for exactly the controls the list shows
right now (tab + search), e.g. search "fmc", then click **gaze**. With more than 20 controls the
button asks for a second click and says what it will do ("all off? 73").

**Only selected controls:** the button **gaze: all controls** switches this aircraft to **gaze: only
selected controls**. The gaze then picks nothing until you switch **gaze** on for the controls you
want (tab **Gaze on** lists them). Together with a larger gaze size this makes eye tracking much
easier: a few knobs, each with a large area. The hands keep working on every control.
**Edit looked-at control...** still opens a control you look at when its gaze is off.

Changes are saved into `profiles/<aircraft>.json` one second after the last click (entry keyed by
`label` + `match`, as in the template; notes `_…` in that entry are kept; an entry that changes
nothing is removed). Before the first save VRKnob copies your file to `<aircraft>.json.bak`, because
the editor rewrites the file (comments are lost, the layout changes). Close with `vrknob/edit`, the
**close** button or the window's close box.

Updating VRKnob (copying a new `VRKnob/` folder over your installation) keeps your own profiles:
they are not part of the download. Profiles from VRKnob 0.1.0 test builds that sit directly in
`profiles/` (`Cessna_172SP.json`, `b738_4k.json`) now count as your own; delete them to use the
community versions.

## Format

```json
{
  "version": 1,
  "aircraft": { "studio": "Laminar Research", "author": "Laminar Research - dmax3d.com", "name": "Cessna Skyhawk" },
  "controls": [
    { "label": "Heading bug (autopilot)", "match": "command_knob sim/autopilot/heading_up sim/autopilot/heading_down", "invert": true, "step": 5 },
    { "label": "Rotating beacon light - located on the tail", "push": { "flip": "sim/cockpit2/switches/beacon_on" } }
  ]
}
```

At the root, `"gaze_only_selected": true` limits the gaze to controls with `"gaze": true`.

Selecting controls (an entry applies to every control it selects; later entries win):

| key | meaning |
| --- | --- |
| `match` | signature of any manipulator of the control: `<type> <commands…> <datarefs…>` (copy it from the template) |
| `label` | exact label (tooltip) of the control or one of its parts |
| `object` | optional: substring of the OBJ file name, to tell identical controls in different objects apart |

Per-control fields:

| key | meaning |
| --- | --- |
| `ignore` | `true`: off for the gaze and the hands |
| `gaze`, `hands` | `true` / `false`: responds to the gaze / the VR controllers. Default `true`; `gaze` defaults to `false` with `gaze_only_selected` |
| `gaze_size`, `hand_size` | response area for the gaze / the VR controllers, 1 to 5 times the control's size (default 1) |
| `detent_steps` | `false`: a lever with detents (e.g. flaps) moves in fixed steps instead of detent to detent |
| `axis_max_rate_hz` | click rate at full stick deflection for this control (joystick axis input) |
| `invert` | `true`: swap cw/ccw (and cw2/ccw2) |
| `group` | control list group: an automatic group title ("Area \| Side \| Name") or a new name (created in the control's own area/side) |
| `swap` | `true`: exchange the turn channels: `cw`/`ccw` act as `cw2`/`ccw2` and vice versa (applied first; bindings of `cw2` then apply to the physical `cw`) |
| `step`, `step2` | per click: value delta for value knobs/levers, or how many times a command runs for command knobs (primary / secondary channel) |
| `cw` `ccw` `cw2` `ccw2` `push` `pull` `push_left` `push_right` | input binding (below); `push2` is an older name of `pull` |
| `accel_cutoff1_hz`, `accel_cutoff2_hz`, `accel_rate1_hz`, `accel_rate2_hz` | encoder acceleration for this control (see below; `accel_cutoff1_hz: 0` = off) |
| `hold_fast_s`, `hold_rate_hz` | a turn press held longer than this drives the knob at this rate (`0` = off) |
| `bounce_max_s`, `bounce_ratio`, `reverse_window_s` | bounce and reverse filters for this control (see below) |

Input bindings:

| binding | effect |
| --- | --- |
| `"default"` / `"none"` | the manipulator's own behaviour / do nothing |
| `{ "command": "sim/…" }` | turn: run once (× `step`); push: held while the button is held |
| `{ "dataref": "x", "add": d, "min": a, "max": b, "wrap": true }` | add `d` (clamped, or wrapped) |
| `{ "dataref": "x", "set": v }` | set `v` |
| `{ "dataref": "x", "toggle": [v1, v2] }` | switch between `v1` and `v2` |
| `{ "flip": "x" }` | run the control's own cw action if `x` is 0, else its ccw action (push on a rocker switch) |

Keys starting with `_` are ignored (notes). Problems are reported in `Log.txt` (`VRKnob: profile …`).

### Added controls (`add`)

Some aircraft handle part of their cockpit in their own plugin, with no OBJ manipulator VRKnob could
find. The ToLiss Airbus pushbuttons (overhead, ECAM, MCDU, FCU push/pull) are an example. For those you
can add a control yourself:

1. Look at the button and choose **Plugins > VRKnob > Add control where I look...** (command
   `vrknob/add_control`). VRKnob puts a small round target where your gaze meets the panel, names it
   "Added 1" and opens its editor.
2. **rename** (top right in the editor) gives it a real name. Then bind its inputs: select an input
   (e.g. `push`) and use **type command** to type the aircraft's command, e.g.
   `toliss_airbus/aircondcommands/Pack1Toggle`. Ctrl+V pastes a command you copied on the desktop
   (Windows). Aircraft usually list their commands in their manual or in X-Plane's
   **Settings > Keyboard**.
3. **delete control** in the editor removes it again.

In the file, an added control is an entry with `"add"` and a `label` (its identity; no `match`):

```json
{ "label": "PACK 1", "add": { "at": [-0.1310, 1.0405, -1.8820], "radius": 0.012 },
  "push": { "command": "toliss_airbus/aircondcommands/Pack1Toggle" } }
```

`at` is the centre in the cockpit frame (metres, as `obj8dump --controls` prints centres); `radius` is
optional (default: setting `added_control_radius_m`, 0.012 m). Added controls do nothing until an input
is bound. They are not listed in the template.

### Fixed dataref values (`dataref_values`)

```json
"dataref_values": { "1-sim/vrManipsVisible": 0 }
```

VRKnob uses these values instead of the sim's whenever it decides which parts are visible and where
moving parts are. The aircraft itself is not changed. Use this when an aircraft hides its manipulators
in a mode where VRKnob should still use them. The ToLiss Airbus does this in VR, where its plugin handles
the knobs itself. The log lists each fixed value at load (`VRKnob uses … (dataref_values)`).

### Panels that count as moving (`static_datarefs`)

```json
"static_datarefs": ["ckpt/panelsCheck"]
```

VRKnob only uses fixed cockpit geometry to decide what blocks your gaze and where the cross sits.
Anything a dataref rotates or moves (yokes, levers, needles) is left out. Some aircraft put whole
panels under an animation that stays at 0 in flight; the ToLiss does this with `ckpt/panelsCheck`.
The gaze then passes through those panels, and the cross and added controls land on the wall behind
them. Geometry moved only by the datarefs listed here counts as fixed. If one of them changes after
all, VRKnob rebuilds the cockpit. `obj8dump <acf> --controls` lists the datarefs that move the most
geometry near the pilot (`moving geometry near the pilot …`); a panel dataref with many triangles there
is a candidate.

## Global settings (`settings.json`)

**Settings window:** **Plugins > VRKnob > Settings...** (command `vrknob/settings`, bindable to a
joystick button) shows every setting below on five pages (Targeting, Gaze, Display, Encoder, Axis),
in VR as a VR window. Click `-`/`+` (or `<`/`>`, `switch`), or turn the mouse wheel over a row;
`default` resets the row. Values that differ from the default are blue. Changes apply at once and
are saved to `settings.json` a second later (keys VRKnob doesn't know are kept, comments are lost);
highlight, cross and gaze-geometry changes rebuild the overlays (under a second).

`settings.json` in the plugin folder holds the global defaults; `settings.defaults.json` (rewritten
on every start) lists every key with its default value.

### Controls

| key | default | meaning |
| --- | --- | --- |
| `detent_steps` | true | levers with detents (e.g. the C172 flaps 0/10/20/30°) move one detent per click |
| `occlusion_near_m` | 0.35 | cockpit geometry closer than this to your eye (own seat, armrest, HUD unit) doesn't block the gaze |
| `concentric_primary` | `"outer"` | which knob of a concentric pair `cw`/`ccw` turn: `"outer"`, `"inner"` or `"gazed"` |

**Four buttons:** `vrknob/push` (btn 1: push / up), `vrknob/pull` (btn 2: pull / down),
`vrknob/push_left` (btn 3), `vrknob/push_right` (btn 4). Each acts like holding a mouse click on the
looked-at control: the command is held from press to release, so spring-loaded switches (Zibo GPU,
generators, APU START, fire and extinguisher tests; C172 magneto key in START) work. The mapping
comes from the model:

| control | push | pull | push_left | push_right |
| --- | --- | --- | --- | --- |
| up/down switch | up (first command) | down (second command) | | |
| left/right switch | | | command with `lft`/`left` | command with `rgt`/`right` |
| single button / dataref push | the button | | | |
| knob with push and pull commands (Airbus style) | `…push…` | `…pull…` | | |

Anything without a clear hint fills the free buttons in the order push, pull, left, right. The info
window lists what each button does; a profile can change any of them (`"pull": {"command": "…"}`).

`turn_holds_switches` (default false): if true, `cw`/`ccw` on switches also hold the command while
the turn input is pressed (spring switches then react to encoder clicks).

Profiles are per `.acf` file: the Zibo's `b738.acf` and `b738_4k.acf` use `b738.json` and `b738_4k.json`.

### Joystick axis instead of an encoder

A self-centring stick axis (e.g. a gamepad thumbstick) can drive `cw`/`ccw` (`axis_turn`) and
another one `cw2`/`ccw2` (`axis_turn2`). Deflection beyond the deadzone becomes a click rate, linear
up to `max_rate_hz` at full deflection (optionally with `expo` for finer control near the centre);
positive = cw, negative = ccw. Like encoder clicks, the steps lock the looked-at control.

1. In X-Plane's joystick settings set that axis to "none" (so it does nothing else).
2. **Plugins > VRKnob > Learn axis for cw/ccw** (command `vrknob/axis_learn_turn`), then move the
   stick fully to one side within 10 s: the axis index is stored in `settings.json`.
   Same for `cw2`/`ccw2` with `vrknob/axis_learn_turn2`.

```json
"axis_turn": { "index": 7, "invert": false, "deadzone": 0.1, "max_rate_hz": 50, "expo": 0 }
```

| key | default | meaning |
| --- | --- | --- |
| `index` | -1 (off) | axis number (`sim/joystick/joystick_axis_values`); set by the learn command |
| `invert` | false | swap cw and ccw |
| `deadzone` | 0.1 | ignored deflection around the centre (fraction of half the travel) |
| `max_rate_hz` | 50 | clicks per second at full deflection (one per frame at most, so ~45 in VR) |
| `expo` | 0 | 0 = linear, 1 = cubic (finer near the centre) |

### Highlight

One **global look** (the flat keys below) is used by the gaze and both controllers. The gaze and each
controller can have an **own look** instead (`gaze_highlight_own` + `gaze_look`, `xr_left_highlight_own`
+ `xr_left_look`, `xr_right_highlight_own` + `xr_right_look`): an object with the same keys, where
`style` stands for `highlight_style`. In the settings window (tab **Highlight**, "Edit the look of"),
switching an own look on starts it as a copy of the global look.

| key | default | meaning |
| --- | --- | --- |
| `highlight` | true | gaze highlight on/off (controllers: `xr_left_highlight`, `xr_right_highlight`, default off) |
| `highlight_style` | `"ring"` | see the styles below |
| `focus_color`, `locked_color` | light blue | `[r, g, b, a]`; X-Plane 12 can't draw plugin objects see-through, so `a` only darkens the colour (mesh, dither and the lights use only r, g, b) |
| `ring_size` | `"relative"` | `"relative"`: the ring follows each control's size (`ring_gap`, `ring_gap_min_mm`); `"absolute"`: one diameter for every control (`ring_diameter_mm`) |
| `ring_gap` | 0.10 | relative: gap between control and ring as a fraction of the control's radius; below 0 the ring shrinks into the control's click area (down to -0.5) |
| `ring_gap_min_mm` | 2.0 | relative: ... but at least this many millimetres (only while `ring_gap` >= 0) |
| `ring_diameter_mm` | 12 | absolute: inner diameter of the ring in millimetres |
| `ring_width_mm` | 1.5 | line width in millimetres, the same for every control |
| `ring_locked_width` | 2.0 | the locked ring is this many times wider |
| `dither_cell_mm` | 0.8 | dither: checkerboard cell size |
| `glow` | false | ring, brackets, dashed, dither, mesh, shell: the highlight also lights itself: unchanged by day, glowing at night |
| `glow_luminance` | 0 | glow brightness in nits (`GLOBAL_luminance`); 0 = X-Plane's default |
| `flashlight` | false | any style: a small light in front of the control shines on it; shows at night, hardly by day |
| `flashlight_size`, `flashlight_brightness` | 1.0, 1.0 | flashlight: reach factor, brightness (alpha) |
| `halo_dots` | 8 | halo: lights around the control; 1 = one glow on its centre |
| `light_falloff` | `"soft"` | halo: `"soft"` (bright centre) or `"flat"` (even disc with a soft edge) |
| `light_size`, `light_brightness` | 1.0, 1.0 | halo: size factor, brightness (alpha) |
| `light_dot_size`, `light_dot_brightness` | 1.0, 0.35 | light_dot: size factor (1 = about the ring size), brightness (alpha) |
| `dot_size_mm`, `dot_brightness` | 3.0, 0.35 | dotted_shell: diameter of each dot in mm (the same on every control), brightness (alpha) |
| `mesh_period_m` | 0.006 | grid spacing of the mesh highlight in metres |
| `highlight_blend` | `"plain"` | mesh / shell: `"glass"` adds BLEND_GLASS; has no effect for plugin objects in X-Plane 12 (experiments only; not in the settings window) |

Styles (`ring` to `light_dot` are drawn in front of the control and turned towards you; `halo`,
`light_dot` and `dotted_shell` are lights, which X-Plane blends with what is behind them):

| style | look |
| --- | --- |
| `"ring"` | thin ring (locked = wider) |
| `"brackets"` | the ring's four corners only |
| `"dashed"` | dashed ring |
| `"dither"` | ring as a fine checkerboard (see-through at a distance; widen it with `ring_width_mm`) |
| `"halo"` | soft glowing light dots around the control |
| `"light_dot"` | one flat, faint light over the control: a tinted disc |
| `"dotted_shell"` | small light dots spread over the control's surface (about 40); follows its animation |
| `"mesh"` | see-through grid over the control that follows its animation |
| `"shell"` | solid shell that follows its animation |

Change the style in the settings window (applies within a second), or in the file, then **Reload
settings and profile**.

### Encoders

Pick a preset with `"encoder_preset"`; any encoder key you also write into `settings.json`
overrides the preset's value (so remove keys you don't mean to override).

| preset | for |
| --- | --- |
| `"default"` | clean encoders and plain buttons |
| `"tca_boeing"` | Thrustmaster TCA Quadrant Boeing autopilot knob: bounces, and reports fast turns as one long press |

How a turn press is handled:

1. **Bounce filter:** a press in the same direction is dropped if it comes less than
   `bounce_max_s` after the previous press **and** less than `bounce_ratio` × the last real
   interval. Relative, so it adapts at once to the turning speed.
2. **Reverse filter:** a press in the other direction within `reverse_window_s` of the last
   accepted press is dropped.
3. **Click-rate acceleration** (clean encoders): from `accel_cutoff1_hz` clicks per second the
   knob is driven at `accel_rate1_hz`, from `accel_cutoff2_hz` at `accel_rate2_hz`; it stops
   about 1/`accel_cutoff1_hz` s after the last click or on a direction change.
4. **Hold = fast:** a press held longer than `hold_fast_s` drives the knob at `hold_rate_hz` until
   released (plain buttons, and the TCA's fast turns).

X-Plane runs a command at most once per frame, so rates above the frame rate have no extra effect.

| key | default | tca_boeing | meaning |
| --- | --- | --- | --- |
| `bounce_max_s` | 0 (off) | 0.15 | bounce filter: max gap to the previous press |
| `bounce_ratio` | 0.25 | 0.25 | bounce filter: max fraction of the last real interval |
| `reverse_window_s` | 0.05 | 0 (off) | drop a reverse press this soon after a press |
| `accel_cutoff1_hz` / `accel_cutoff2_hz` | 8 / 15 | 8 / 15 | click rates for acceleration level 1 / 2 (cutoff1 0 = off) |
| `accel_rate1_hz` / `accel_rate2_hz` | 20 / 40 | 20 / 40 | steps per second at level 1 / 2 |
| `hold_fast_s` | 0.4 | 0.13 | a press held longer than this drives the knob |
| `hold_rate_hz` | 40 | 40 | steps per second while held (0 = off) |

Known TCA limitation (from a recorded trace): when spun very fast the knob itself sometimes
reports the wrong direction; no software filter can recover that.
