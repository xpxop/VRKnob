# VRKnob per-aircraft profiles

A profile changes how VRKnob treats individual controls of one aircraft. File name = the
aircraft's `.acf` file name without extension, e.g. `Cessna_172SP.json` for `Cessna_172SP.acf`.
Edit, then use **Plugins > VRKnob > Reload settings and profile** (command `vrknob/reload`).

**Templates:** every time an aircraft loads, VRKnob writes `profiles/templates/<aircraft>.json`
listing all its controls (label, `match` signature, parts). Copy the entries you need into
`profiles/<aircraft>.json` and add fields. The template itself is a valid (no-op) profile.

**Careful:** copying a new `dist/VRKnob/` over your installation replaces the shipped example
profiles in this folder; keep your own edits under a different name or back them up.

## Format

```json
{
  "version": 1,
  "controls": [
    { "label": "Heading bug (autopilot)", "match": "command_knob sim/autopilot/heading_up sim/autopilot/heading_down", "invert": true, "step": 5 },
    { "label": "Rotating beacon light - located on the tail", "push": { "flip": "sim/cockpit2/switches/beacon_on" } }
  ]
}
```

Selecting controls (an entry applies to every control it selects; later entries win):

| key | meaning |
| --- | --- |
| `match` | signature of any manipulator of the control: `<type> <commands…> <datarefs…>` (copy it from the template) |
| `label` | exact label (tooltip) of the control or one of its parts |
| `object` | optional: substring of the OBJ file name, to tell identical controls in different objects apart |

Per-control fields:

| key | meaning |
| --- | --- |
| `ignore` | `true`: the control is not a gaze target |
| `invert` | `true`: swap cw/ccw (and cw2/ccw2) |
| `step`, `step2` | per click: value delta for value knobs/levers, or how many times a command runs for command knobs (primary / secondary channel) |
| `cw` `ccw` `cw2` `ccw2` `push` `push2` | input binding (below) |
| `accel_cutoff1_hz`, `accel_cutoff2_hz`, `accel_rate1_hz`, `accel_rate2_hz` | encoder acceleration for this control (see below; `accel_cutoff1_hz: 0` = off) |
| `repeat_hz`, `repeat_delay_s` | auto-repeat while a turn button is held: steps per second (`0` = off) and delay |
| `debounce_s`, `reverse_window_s` | drop same-direction clicks closer than this / a reverse click this soon after a click (`0` = off) |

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

## Global settings (`settings.json`)

`settings.json` in the plugin folder holds the global defaults; `settings.defaults.json` (rewritten
on every start) lists every key with its default value.

Encoder acceleration is stepped. Below `accel_cutoff1_hz` clicks per second, every click is one
step. Above it the individual clicks are no longer counted: the knob is driven at a fixed rate
(`accel_rate1_hz`, or `accel_rate2_hz` above `accel_cutoff2_hz`) for as long as the clicks keep
coming, and stops about 1/`accel_cutoff1_hz` seconds after the last click or on a direction change.
X-Plane runs a command at most once per frame, so rates above the frame rate have no extra effect.

Encoder keys:

| key | default | meaning |
| --- | --- | --- |
| `accel_cutoff1_hz` | 8 | clicks per second from which the knob is driven at `accel_rate1_hz` (0 = no acceleration) |
| `accel_cutoff2_hz` | 15 | clicks per second from which the knob is driven at `accel_rate2_hz` |
| `accel_rate1_hz` / `accel_rate2_hz` | 20 / 40 | steps per second at acceleration level 1 / 2 |
| `repeat_hz` / `repeat_delay_s` | 40 / 0.4 | auto-repeat while a turn button is held (0 = off) |
| `debounce_s` | 0 | drop same-direction clicks closer than this (bouncing contacts) |
| `reverse_window_s` | 0.05 | drop a reverse click arriving this soon after a click (encoder jitter) |
