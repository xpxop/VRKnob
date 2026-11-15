# VRKnob in-sim smoke tests

X-Plane CLI scripts (`--script`, see "Testing in X-Plane" in `XPSDK430/XPlane-Plugin-SDK.md`).
`build.sh` copies this folder to `dist/VRKnob/sim-tests/`.

Run from the X-Plane folder (desktop, not VR):

```
X-Plane.exe --script="Resources/plugins/VRKnob/sim-tests/c172_smoke.txt"
```

Results go to `Log.txt` (search for `expect`); every failed `expect` also saves a screenshot in
the X-Plane folder. The script quits X-Plane at the end.

## c172_smoke.txt (Laminar C172)

The head-pose datarefs `sim/graphics/view/pilots_head_*` are writable, so the script "looks" at a
control by setting them to poses recorded with the head probe (desktop marks 11, 13, 14), then
sends the `vrknob/*` commands and checks the effect:

1. plugin ready (`vrknob/status/ready == 1`);
2. heading bug: 3 × `vrknob/cw` → 100° becomes 103°, lock taken, released after the 1.5 s timeout;
3. baro: `vrknob/push` → 29.92 inHg;
4. battery switch: `vrknob/cw` → on, `vrknob/ccw` → off;
5. `vrknob/toggle` off: inputs are ignored; toggled back on.

Timing: the script format has no "wait until", so it waits 45 s after `acf` plus 10 s after
switching to the 3D cockpit. On 2026-11-14 the C172 took about 22 s to load in the sim and VRKnob
needed another ~4 s to build the cockpit and load the overlays. A failed `expect` stops the run,
saves `Expected ….png` / `.rep` in the X-Plane folder, and quits.

The scripts have no comments because the CLI script format doesn't document any.

## zibo_smoke.txt (Zibo mod 737-800, `Aircraft/B737-800X/b738_4k.acf`)

Needs the swaps of the community profile `profiles/community/b738_4k.json` (heading on `cw`, bank
angle on `cw2`, baro on `cw`). An own `profiles/b738_4k.json` is used instead when present; it must
keep those swaps. The poses look from the default pilot eye at each control centre; they come from
`obj8dump … --explain N` ("aim pose") and are checked offline in `tests/test_profile.cpp`.

1. plugin ready;
2. MCP heading: 100° + 3 × `vrknob/cw` → 103°, lock taken;
3. bank angle on the same knob: 5 × `vrknob/ccw2` → position 0, 2 × `vrknob/cw2` → 2; lock released
   after the timeout;
4. Capt baro: 29.92 + 3 × `vrknob/cw` → 29.95 inHg (or 30.01 when the EFIS is in hPa: 1 hPa per
   click); both pass;
5. logo light: `vrknob/push` → on, again → off;
6. `vrknob/toggle` off: push is ignored; toggled back on.

It waits 120 s after `acf` (the Zibo took ~53 s from loading to VRKnob's overlays on 2026-11-15)
and 15 s after switching to the 3D cockpit. The Zibo sets the start values by `dref set`
(`mcp_hdg_dial`, `baro_sel_in_hg_pilot`, `logo_light`). If X-Plane reports one of them as not
writable, that step fails; the bank angle step only uses commands.
