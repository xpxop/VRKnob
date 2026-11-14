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

The script has no comments because the CLI script format doesn't document any.
