# Plan: "Look-and-turn" VR knob plugin (VRKnob), X-Plane 12 first, MSFS 2024 on hold

> **Living document.** Claude updates the status sections whenever a step finishes, a test result comes in, or the plan changes, and tells the user each time. Working rules and build commands are in `CLAUDE.md`.

## Status at a glance (last updated 2026-11-28, version 1.0.2 released; OpenXR layer Step 1 verified on branch `openxr`)

| Step | What | State |
| --- | --- | --- |
| 1 | Toolchain + scaffold (CMake/Ninja presets, clang-cl + xwin cross build, minimal plugin) | ✅ done: builds on Linux; plugin loads in X-Plane 12.4.3 on Windows, VR enter/exit seen |
| 2 | Spike A: head pose in VR (`headprobe`) | ✅ done: gaze = `pilots_head_*` (HMD pose, CG-relative); 15 aimed marks, mean error 0.5°, max 1.1°, no bias; instance overlays work in VR and desktop |
| 3 | Spike B: OBJ8/ACF parser + `obj8dump`, checked against the C172 | ✅ done; verified in the sim (172 ms, 42/42 objects, 155 manipulators) |
| 4 | Milestone 1 MVP (C172, desktop then VR) | ✅ done: gaze targeting, highlight/cross, lock, encoder actuation, info window, push-to-lock; smoke test passes in the sim (12/12) |
| 5 | Milestone 2: M2a settings + profiles, M2b encoder handling, M2c moving parts, M2d remaining types, M2e Zibo 737 stress test | ✅ done: M2a–M2e; Zibo 737 stress test passed (buttons, axis input, example profile, `zibo_smoke.txt` 15/15) |
| 6 | Milestone 5: M5a settings window, M5b control editor, M5d distribution (M5c sound dropped) | ✅ M5a, M5b (editor, list, ignore/activate all, groups), M5d (release zip, version, community profiles); MIT licence; on GitHub (xpxop/VRKnob); **release v1.0.2** (tag + GitHub release; v1.0.1 before) |
| 6b | Plugin-driven cockpits (ToLiss A321): added controls, dataref_values, scene refresh, diagnostics snapshot | ✅ done: tested in VR (added controls, rename, paste, static_datarefs for the ToLiss panels); profiles carry the aircraft identity (1.0.2) |
| 7 | M6 VR controller pointing + M3 eye tracking via VRKnob's OpenXR layer (branch `openxr`) | ▶ Step 1 ✅ verified in VR (layer loads, X-Plane's controllers unaffected, crosses exactly at X-Plane's laser); Step 2 ✅ per-hand targeting verified; Step 2b (colours, lasers, per-hand settings) built; Step 3 ✅ controller buttons via the layer (hold grip), vibration, touch mode verified; Step 3b (grip lock, laser/cross options, stick-only hand axes) built, sim test pending |
| 7+ | M4 MSFS | ⏸ |
| – | MSFS 2024 adapter | ⏸ on hold |

**Next action:**
0. **User:** branch `openxr`, Step 3b sim test (status log 2026-11-29); decide whether other controller types get button support now (§8 M6, "Other controllers").
1. **User:** check 1.0.2: `Log.txt` shows `aircraft: "…" by … / …` and the loaded profile; **Plugins > VRKnob** shows a greyed `Profile: …` line; after the first edit, your own profiles (e.g. `a321.json`) contain `"aircraft"`.
2. **User:** rerun `sim-tests/c172_smoke.txt` and `sim-tests/zibo_smoke.txt` after larger changes (regression check).
3. **Claude:** next milestone, to be chosen with the user. **M3 (eye tracking)** starts when the user's eye-tracking headset arrives. M6 pointing (Path B) will be decided with it. First step then: a `Log.txt` with the new headset in VR, to see whether the runtime offers `XR_EXT_eye_gaze_interaction`.

### Status log
- **2026-11-14:** Project laid out. MSFS put on hold, X-Plane first. The SDK docs (`XPSDK430/XPlane-Plugin-SDK.md`) and the C172 files were reviewed, and their findings are folded into this plan (§3, §4). Toolchain set up: clang/lld 20, ninja and xwin. clang 18 was rejected because the current MSVC STL needs clang ≥ 19.
- **2026-11-14:** Step 1 done.
  - `./build.sh all` builds `dist/VRKnob/{lin_x64,win_x64}/VRKnob.xpl` plus `VRKnob.pdb`; the unit test passes.
  - Windows `Log.txt` (`xp12_files/Log.txt`): `VRKnob: version 0.1.0 starting (X-Plane 12431, XPLM 430)`. Then the enable, plane-loaded, livery-loaded, deferred-init, entered-VR, exiting-VR, disable and stop messages all appear as expected.
  - Note from the log: `XPLMGetNthAircraftModel` returns mixed separators (`C:\X-Plane 12/Aircraft/...`) even with native paths on. Path handling must accept both `\` and `/`.
  - Note from the log: the VR runtime is Virtual Desktop's VDXR 1.1.0 through OpenXR, with Oculus Touch controllers. It advertises `XR_EXT_eye_gaze_interaction` and `XR_FB_eye_tracking_social`, which is relevant for Milestone 3 (eye tracking).
- **2026-11-14:** Step 3 done on the host.
  - New core code: `core/obj8` (geometry, ANIM stack with keyframes, `CMND=`, `[idx]`, hide/show, LOD, the full `ATTR_manip_*` grammar with tooltips, detents/wheel/keyframe modifiers, posed manipulator geometry), `core/acf`, `core/paths` (mixed separators, `..`, case-insensitive fallback), `core/aircraft` (ACF plus every attached OBJ).
  - `tools/obj8dump` and 17 unit tests: fixtures, plus 4 C172 regression tests with 229 assertions.
  - Results: all 42 C172 objects parse. The cockpit has 159 `ATTR_manip` lines, which give **154 manipulator definitions** (147 interactive + 7 noop); the 5 other lines are `none`/`wheel`/`keyframe` modifiers. The bobblehead adds one `command` manipulator. The type counts match §4.3. The heading bug is bound to `sim/autopilot/heading_up/down`, centre (−0.217, 0.171, 0.368) m.
  - Real-world quirks found and handled: a malformed number `-2.5.000000` in `vor1_gs_ag.obj` is read leniently as −2.5, like X-Plane's atof. `ANIM_trans`/`ANIM_rotate` without values or a dataref (static transforms) appear in `lights.obj`.
  - **Frame finding:** ACF `_pe_xyz` × 0.3048 = (−0.244, 0.460, 1.067) m is the pilot eye **in the cockpit-OBJ frame**: +x right, +y up, −z forward; the panel is at z ≈ 0.37, the front seats at z 0.7–1.55. The heading bug is seen about 22° below level from there. Spike A now only has to confirm how the head datarefs relate to this frame.
  - Plugin: on `PLANE_LOADED` it loads the aircraft on a worker thread (`xplane/src/aircraft_loader.*`) and logs a summary. Full parse ≈ 0.5 s in a debug build.
- **2026-11-14:** Step 3 verified in the sim. Log: `aircraft parsed in 172 ms: 42/42 objects, 155 manipulators (148 interactive)` with the expected type counts, so the real Windows paths resolve.
- **2026-11-14:** Step 2 (head probe) built.
  - New: `core/frames` (aircraft↔world transforms from local_xyz + psi/theta/phi, camera pose from modelview, heading/pitch → direction; 6 tests) and `xplane/src/headprobe.*` plus `dataref.h`.
  - New `Plugins > VRKnob` menu.
  - Fix: `XPLM302` was missing from the SDK defines; `xplm_Phase_Modern3D` needs it.
- **2026-11-14:** First VR try. Aiming at a control without a visual reference was impractical, and no log was produced. Added visual aids, drawn with OpenGL from the Modern3D callback (`xplane/src/gl_draw.*`; links `opengl32`/libGL):
  - **Green head-locked reticle** at the centre of the HMD view. It's computed from the per-eye modelview, so it follows the headset by construction. It sits at the head centre (eye position ± IPD/2, with IPD measured from the left/right eye pair), at the target's distance, so both eyes converge on it.
  - **Pulsing highlight** of the next target for both frame hypotheses: **yellow** = OBJ frame is the aircraft frame, **magenta** = OBJ = aircraft + CG offset.
  - The desktop window crosshair is gone; the reticle covers desktop too.
  - New core helper `head_center()` with a test (24 tests).
- **2026-11-14:** Second VR test (`xp12_files/Log.txt`).
  - **No overlays were visible.** The diagnosis: the Modern3D draw callback never delivered a matrix; no `mv` source appeared in 1,584 samples. The SDK docs strongly recommend instancing for in-world markers anyway.
  - **Key results:**
    - **`pilots_head_*` follows the HMD in VR**: heading covers the full circle, pitch −42…+37°, roll ±21°, and the position moves.
    - In the aircraft frame it equals `XPLMReadCameraPosition` to within 0.1 mm, with the same direction. So **the gaze ray can be taken from `pilots_head_*` in the flight loop**; no draw callback is needed. This also validates `aircraft_to_world()`.
    - **`pilots_head_*` is CG-relative.** In the desktop default view, `pilots_head + (0, cgY, cgZ)·0.3048` = (−0.244, ~0.46, ~1.0) m, matching ACF `_pe_xyz` (−0.244, 0.460, 1.067). The SDK docs also say the aircraft matrix's origin is "the aircraft's nominal CG". → **OBJ coordinates = aircraft (CG) frame + cg_offset** (the "cg"/magenta hypothesis). Aimed marks will confirm the residual.
    - Dataref introspection found no further HMD-pose datarefs under `sim/graphics/VR/`.
  - **Change:** the overlays are now **XPLMInstance objects**, generated at runtime (`core/obj_writer`: OBJ8 writer, uncompressed PNG palette writer, reticle and inflated-shell geometry; 3 tests, 27 in total).
    - They're written to `<plugin>/generated/` and loaded through a path relative to the X-Plane folder.
    - The highlight is instanced for both hypotheses; the reticle is placed every frame from `XPLMReadCameraPosition`, 0.9 × the target distance ahead.
    - OpenGL drawing (`gl_draw.*`) and the OpenGL link were removed.
    - The Modern3D callback stays only as a diagnostic counter (`d3d=` in HP lines).
- **2026-11-14:** Third test (`xp12_files/Log.txt`): **Step 2 done.**
  - The green cross was visible in VR and on the desktop and felt steady. The highlights rendered; **magenta (cg hypothesis) sat on the heading bug and the other controls.** `d3d=calls:0` in every sample confirms the Modern3D callback is never invoked here.
  - 15 aimed marks (10 VR, 5 desktop). Error between the `pilots_head_*` ray and the target centroid:

    | | cg hypothesis | obj hypothesis |
    | --- | --- | --- |
    | VR (marks 1–10) | mean 0.57°, max 0.95° | 61–135° |
    | Desktop (11–15) | mean 0.43°, max 0.70° | 54–131° |

    Signed: mean yaw −0.05°, pitch −0.14°, so there is **no systematic offset to fit**. The residual (≤ 1.1°) is human aiming plus centroid-vs-visual-centre. `pilots_head_*` and `XPLMReadCameraPosition` agree to ≤ 0.03°.
  - **Decision:** gaze ray = `pilots_head_{x,y,z,psi,the}` + (0, cgY, cgZ)·0.3048 in the OBJ frame, read in the flight loop. No draw callback in the product.
  - **Snap-cone sizing (C172, from `obj8dump`):** of 148 interactive manipulators, 73 have a neighbour centroid < 1° away, but these are mostly the same physical knob (rotate + push, e.g. COM volume + squelch, baro adjust + 2992) or concentric GPS knobs. Distinct buttons in dense rows (GPS, autopilot) are 1–1.5° apart, about the aiming error. → The TargetResolver must **group co-located manipulators into one control** and **hit-test the gaze ray against posed manipulator triangles first**, using a small angular cone (≈ 2°) only as a fallback, plus hysteresis.
  - Log warning `XPLMCreateInstance … during a post-flightloop callback. This is discouraged`. Fixed: instances are now created/destroyed in a separate `BeforeFlightModel` flight loop and only positioned in the `AfterFlightModel` loop (positioning after the FM keeps them in step with the moving aircraft).
- **2026-11-14:** User feature requests for Step 4. The user agrees with the close-controls approach (grouping plus hit test). New requests:
  - separate buttons for **primary/secondary** (outer/inner) knobs;
  - **light-blue 50 %** highlight on the focused control (future setting: on/off, colour);
  - a **toggle** for the whole feature;
  - **push-to-lock** (hold a button);
  - the **green cross hovering at the gaze hit point** on the cockpit model while the feature is active.

  Future: a per-aircraft list of responsive or ignored controls (added to M2). A sequencing proposal was sent; it is waiting for the user's OK before Step 4 starts.
- **2026-11-14:** The user approved the Step 4 split (4a–4d, §8) with these decisions:
  - push-to-lock **locks on release**;
  - concentric knobs: **outer = primary** by default, configurable;
  - **stronger blue (≈ 80 %) when locked**.
  - C172 finding: every manipulator in `Cessna_172SP_cockpit.obj` is an invisible hotspot (`ATTR_draw_disable`). The visible cockpit comes from `cockpit_1/2`, `cockpit_panel`, the instruments and others, so the gaze-hit and occlusion tests use those objects.
- **2026-11-14:** **Step 4a done** (host; 36 tests pass, `./build.sh all` clean).
  - New core:
    - `settings.h`: all tunables, including colours, mode, `concentric_primary` = outer | inner | gazed, cone 2°, hysteresis 0.5°, occlusion tolerance 4 cm, scene radius 2.5 m, max hotspot radius 0.15 m;
    - `raycast` (Möller–Trumbore + median-split BVH);
    - `cockpit` (`build_cockpit`: hotspots, scene, control grouping, roles);
    - `resolver` (`gaze_ray`, `TargetResolver`).
  - `obj8dump --controls` lists the grouped controls; `--gaze x y z psi the` resolves one `pilots_head_*` sample.
  - **C172 numbers:**
    - 122 controls from 147 interactive manipulators;
    - 1,524 hotspot and 109k scene triangles within 2.5 m of the eye;
    - build 0.4 s and resolve 39 µs per gaze sample, both in a debug build.
  - **Grouping rule:** parts are merged when their centres coincide, or when the smaller part's centre lies inside a rotary part and it is an inner knob (30–80 % of the outer radius) or a push.
    - G430 outer/inner/push become one control (primary = chapter/coarse = outer, secondary = page/fine, push = cursor/nav-com).
    - Each volume knob is grouped with its push ID/squelch, the dimmer pairs with each other, and baro adjust with 29.92.
    - Same-size switch rows stay separate. A test showed that inner knobs stick out of the outer knob's bounding sphere, so only the centre is tested.
  - **Results:**
    - **All 15 recorded probe marks resolve directly to their targets** (now a regression test).
    - Synthetic gaze from the pilot eye to every control: **120/122 correct**. The misses are the joke bobblehead hotspot, shadowed by the overlapping "Something inside…", and the door handle at the side, which isn't reachable from the default eye.
  - **Finding:** the C172 has an invisible "Hide/show the yokes" hotspot (r = 0.28 m) over the yoke area that swallowed panel buttons behind it. Hotspots larger than `max_control_radius_m` (0.15 m) are now ignored and listed as warnings. This is a candidate for the M2 per-aircraft ignore list.
  - Simplifications for the MVP: moving geometry (yoke, levers) isn't used as a gaze surface or occluder, and hide states are evaluated once at aircraft load.
- **2026-11-14:** **Step 4b built** (host; 39 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - New `xplane/src/controller.*`:
    - commands `vrknob/toggle`, `vrknob/hold` and `vrknob/mode_toggle`, with menu items with checkmarks;
    - the cockpit (and overlay files) built on a worker thread after each aircraft load; the hide/ANIM datarefs are sampled on the main thread first (`referenced_datarefs()`);
    - per-frame gaze resolve after the FM; instances created/destroyed before the FM;
    - `FOCUS` log lines (with the head pose, so `obj8dump --gaze` reproduces them) and `GAZE` timing every 30 s.
  - **Overlays:**
    - one object per control (inflated hotspot shell) with two colour variants, focus 50 % and locked 80 % (locked is used from 4c);
    - one cross object with 20 size variants (0.25–3.5 m, about 1° arms).
    - The variant is chosen through the instance dataref `vrknob/overlay/variant`, registered before any object loads. Instances are never re-created just to change colour or size.
    - Objects load synchronously, 12 per frame, to avoid async callbacks outliving the plugin.
    - Files go to `generated/ctl/g<N>/`; the probe moved to `generated/probe/`.
  - New core: `make_obj8_variants`, `palette_png`/`palette_uv`, `CrossSizes`, `control_triangles`, `referenced_datarefs` (+3 tests).
- **2026-11-14:** **Step 4b verified in the sim** (`xp12_files/Log.txt`, VR + desktop). The cross and highlight work. The user found **gazing through moving parts (the yoke) at the panel works very well**, so that stays the default.
  - New setting `moving_parts_occlude` (default false). When on, moving geometry is included in the gaze/occlusion scene, frozen in its load-time pose (C172: 109k → 135k triangles); +1 test, 40 in total.
  - **Log numbers:**
    - cockpit built in 134 ms (release, worker thread): 124 controls, because live dataref values show the yoke-mounted AP DISCONNECT and trim buttons;
    - all 124 highlight objects and the cross loaded; no `E/PLG` warnings (the pre-flightloop fix works);
    - resolve **≈ 20 µs per frame** on average (max 145 µs over about 20,000 samples).
  - **Focus behaviour:** 373 focus changes: 71 direct hits, 210 cone picks, 92 "none". A → B → A flips: at most 2 per pair over the whole session (baro/OBS1, clock mode/TAS ruler), so **no flicker problem**; hysteresis stays at 0.5°. Gaze distances were 0.44–1.48 m. Push-to-lock released on the intended controls (baro, OBS1/2, magnetos, alternator, transponder, …).
  - The two yoke drag hotspots (r = 0.15 m) are ignored by `max_control_radius_m`, which is fine since yoke drags aren't encoder targets.
  - Cosmetic: X-Plane logs `[VRKnob]: Dataref '…flap_ratio' has been replaced` (also `parking_brake_ratio`, `EGT_deg_C`). These come from sampling the C172's own (old) ANIM dataref names at load. They're harmless (X-Plane maps them) and don't need fixing.
- **2026-11-14:** **Step 4c built** (host; 48 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - New core:
    - `lock` (LockStateMachine, injected time; always-on and push-to-lock; a held push keeps the lock; 4 tests);
    - `actuator`: `plan_actions()` maps cw/ccw/push/release per manipulator type to command once/begin/end or dataref writes (clamped, wrap, toggle, wheel delta, else 5 % of the range); `select_part()` picks the primary/secondary/push part (including `ConcentricPrimary::Gazed`). 4 tests, including the real C172 heading bug, baro push, battery, G430 outer/inner/push and COM volume.
  - Plugin:
    - commands `vrknob/cw|ccw|push` and `vrknob/cw2|ccw2|push2`;
    - releases go to the part the push began on;
    - typed dataref writes (float/double/int, array elements) with a one-time log line for read-only or missing datarefs;
    - the locked control is shown in the stronger blue, also after releasing `hold` in push-to-lock mode;
    - log lines `LOCK`, `UNLOCK (timeout|…)`, `ACT …` and `INPUT … ignored: …`.
  - **Known mapping caveat:** two-command manipulators map cw to the first command in the OBJ. Most C172 knobs list "up" first, but e.g. the ADF card lists "down" first, so it will turn the "wrong" way. Per-control flips belong to the M2 profiles.
- **2026-11-14:** **Step 4c verified in the sim** (`xp12_files/Log.txt`). The user reports everything working.
  - **Log numbers:**
    - 746 actions on 30 different controls: heading bug, baro, OBS1/2, G430 outer/inner/push, TAS ruler, throttle/mixture/flaps, elevator trim, lights, ADF, OAT/EGT knobs, …;
    - 50 timeout unlocks; 7 push-to-lock cycles;
    - no missing commands, no read-only datarefs, no plugin warnings;
    - resolve 14–19 µs per frame.
  - **Observations for the profiles:**
    - `cw` maps to the "down" command on **OBS1/OBS2** (`obs1_down`, `copilot_obs2_down`) and the **DG drift knob** (`DG_sync_down`), as on the ADF card, because the OBJ lists the down command first;
    - **push on rocker switches** (`command_switch_up_down`: beacon, landing light) does nothing, because they only have on/off commands;
    - `cw2`/`push2` on single-part controls is ignored (`no secondary part`), which is correct.
  - **User request:** a per-control behaviour configuration in the per-aircraft profile (added to M2 below).
- **2026-11-14:** **Step 4d built** (host; 48 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Info window** (`Settings::info_window`, default on):
    - a floating window titled "VRKnob", moved into VR on `ENTERED_VR`;
    - visible only while a control is in focus or locked;
    - shows the state (`focus (turn or push to lock)` / `target (release hold to lock)` / `LOCKED 1.2 s`), the control label, and the turn / turn2 / push bindings. Dataref-driven parts show their current value; command-driven parts show their commands.
  - **Status datarefs** (read-only): `vrknob/status/ready` (cockpit built and overlays loaded), `focus` (control index or −1), `locked` (0/1) and `lock_remaining` (s).
  - **Smoke test** `sim-tests/c172_smoke.txt` (+ README; `build.sh` copies it to `dist/VRKnob/sim-tests/`). It "looks" at controls by writing `pilots_head_*` with the recorded desktop mark poses (checked with `obj8dump --gaze`), then checks:
    - the heading bug (3 × cw = +3°, lock and timeout);
    - baro push = 29.92;
    - battery cw/ccw;
    - toggle off ignores input.

    Unverified assumptions: X-Plane keeps written `pilots_head_*` values in the 3D cockpit view, and the CLI script supports `>`/`<` in `expect` and blank lines.
- **2026-11-14:** Step 4d in-sim results.
  - **Info window works well** in VR and on the desktop (user; `xp12_files/Log_manual_test.txt`: 149 actions, locks/timeouts, both modes, toggle, VR enter/exit, no warnings).
  - **Smoke test, first run** (`xp12_files/Log.txt` + `Expected vrknobstatusready == 1.png/.rep`):
    - The script was accepted: the header, blank lines and `acf` parse.
    - It **failed its first check** `vrknob/status/ready == 1` at 32.9 s. The C172 took about 22 s to load (the sim starts flying only then), the cockpit was built at about 32.8 s, and the overlays finished loading at 33.6 s, 0.7 s too late.
    - A failed `expect` aborts the run, saves a screenshot and replay, and quits. So the rest (pose writes, `>`/`<`) is still untested.
    - Fix: wait 45 s after `acf` and 10 s after the view command (README explains the timing).
- **2026-11-14:** **Smoke test passes in the sim; Milestone 1 (MVP) done.** Rerun (`xp12_files/Log.txt`): **12/12 `expect`s succeeded**, 0 failed.
  - Writing `pilots_head_*` from a script does steer VRKnob's gaze in the 3D cockpit: FOCUS on the heading bug, baro and battery, all direct hits.
  - `>`/`<` work in `expect`.
  - Results:
    - heading bug 100 → 103 with 3 × cw, then unlocked after the timeout;
    - baro push = 29.921 inHg;
    - battery cw on / ccw off;
    - toggle off: `INPUT cw ignored: targeting off`, nothing changed.
  - The whole run takes about 77 s, including the sim load.
- **2026-11-14:** **Milestone 2 plan approved** (user):
  - profiles in `VRKnob/profiles/<acf stem>.json`, JSON via nlohmann/json;
  - order M2a → M2e;
  - the M2e stress-test aircraft is the **Zibo mod 737-800** (popular and complex) instead of another Laminar aircraft; its files will go into `xp12_files/`;
  - the separate "instance marker" item is dropped, since the highlight and cross cover it.
- **2026-11-14:** **M2a built** (host; 53 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Core:**
    - nlohmann/json 3.11.3 (FetchContent, pinned SHA-256; private to core);
    - `settings_io` (`settings.json` ↔ `Settings`, one table for reading and writing, warnings on bad keys/values);
    - `profile`: entries select controls by `match` (manipulator signature `<type> <commands…> <datarefs…>`) and/or `label`, optionally `object`. Fields: `ignore`, `invert`, `step`/`step2`, and bindings for cw/ccw/cw2/ccw2/push/push2 (`default`, `none`, `command`, dataref `add`/`set`/`toggle`, `flip`);
    - `build_cockpit(…, profile)`: ignored controls get no hotspots and are skipped by the cone;
    - `plan_input()` (invert → binding → default with step; command knobs repeat `step` times);
    - `profile_template()`. 5 new tests.
  - **Plugin:**
    - `settings.json` is read at start, and written with the defaults when missing;
    - `profiles/<stem>.json` is read on the worker thread; `profiles/templates/<stem>.json` is written on every aircraft load;
    - profile commands and datarefs are checked for existence at load;
    - `vrknob/reload` (menu: "Reload settings and profile") re-reads both and rebuilds the cockpit;
    - the info window shows `[inverted]` and `[profile: …]` notes;
    - `ACT … profile binding` log lines.
  - **Shipped example** `profiles/Cessna_172SP.json` (+ `profiles/README.md`; `build.sh` copies both to `dist/VRKnob/profiles/`):
    - invert OBS1, OBS2, DG drift and ADF card;
    - push = `flip` on all 11 rocker switches, using their cockpit2 state datarefs;
    - ignore the "Something inside…" easter-egg hotspot.

    All 16 entries match (`obj8dump --controls --profile …`).
  - `obj8dump --profile-template` / `--profile <file>`.
- **2026-11-14:** **M2a verified in the sim** (`xp12_files/Log.txt`).
  - `settings.json` was written with the defaults on first start.
  - The profile loaded: 16 entries, 16 controls configured, 1 ignored, and no `does not exist` lines, so all flip state datarefs exist.
  - Two reloads worked; the OBS1 direction changed after the user edited the profile.
  - Push-to-flip toggled the beacon and bus 2 on/off, and switched on the generator and bus 1.
  - **Correction:** the C172 OBS1, OBS2 and DG drift knobs **already turn correctly without `invert`** (cw = `obs1_down` / `DG_sync_down` is right for these knobs). The earlier assumption that cw must run the "up" command was wrong. The inverts were removed from `profiles/Cessna_172SP.json`, including the ADF card's, which lists its commands the same way and wasn't tested. The profile now has 12 entries: 11 rocker flips + 1 ignore. **Lesson:** don't guess knob direction from command names; only add `invert` after the user reports a wrong direction.
- **2026-11-14:** **M2b built** (host; 58 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - Core `encoder` (`EncoderFilter`, one per channel, injected time):
    - debounce (`debounce_s`, default 0 = off);
    - reverse-jitter drop (`reverse_window_s` 0.05 s);
    - acceleration from the smoothed same-direction click interval: ×1 at ≥ `accel_slow_s` 0.15 s, ×`accel_max` 4 at ≤ `accel_fast_s` 0.05 s, linear in between, reset after a pause or reversal;
    - auto-repeat while a turn command is held (`repeat_delay_s` 0.4, `repeat_hz` 10, at most 10 steps per frame).
  - `plan_input(…, scale)`: acceleration multiplies value steps and command repeats of turns, never pushes.
  - Profile per-control overrides: `accel_max`, `repeat_hz`, `repeat_delay_s`, `debounce_s`, `reverse_window_s`. The parameters come from the control that receives the input (locked, else in focus).
  - Plugin:
    - turn commands go through the filter: begin = click, continue = repeat, end = release;
    - `ACT cw x2.5 …` shows acceleration; `INPUT cw dropped (debounce / reverse jitter)`;
    - `settings.defaults.json` is written on every start (all keys with defaults; existing `settings.json` files don't get new keys).
  - 5 new tests (encoder 4, acceleration in plan_input 1, plus profile parse checks).
- **2026-11-14:** M2b in-sim test (`xp12_files/Log.txt`).
  - **Works:** auto-repeat on a held button, and reverse-jitter dropping.
  - **Bug:** fast turning/clicking did not accelerate and the knob seemed frozen. Every accelerated click logged `-> once , once , once` with an **empty command** (1,185 `command  not found` lines), so accelerated clicks did nothing.
    - Cause: `acts.assign(n, acts[0])` in `plan_input` passes a reference into the vector being reassigned. libstdc++ (Linux tests) happens to copy the value first; the MSVC STL (Windows plugin) doesn't. Fixed by copying first.
    - The tests now check the command names. They can't reproduce this platform-specific failure on Linux.
    - **Lesson:** never pass a reference to a container's own element into a call that modifies that container.
  - **Open:** 81 dropped clicks, many in the same direction as the previous click. With the default `debounce_s = 0` only reverse clicks can be dropped, so the user's `settings.json` probably sets `debounce_s` > 0. Dropped-click log lines now name the reason and show `debounce_s` / `reverse_window_s`.
- **2026-11-14:** M2b retest (`xp12_files/Log.txt`).
  - The commands are now correct: an accelerated click ran e.g. 10 × `heading_up`, with no more empty commands.
  - **Still slow when spinning fast.** Root cause, in line with the user's analysis: **X-Plane runs a command only once per frame**, so a burst of 10 `CommandOnce` in one callback moves the knob by one step. Holding a button with `repeat_hz` 50 (one step per frame) turned the heading bug very fast. The user had set `debounce_s` (value unknown), which explains the same-direction drops.
  - **Redesign, following the user's stepped proposal:**
    - below `accel_cutoff1_hz` (8 clicks/s) every click is one step;
    - between the cutoffs, clicks are no longer fired themselves and the knob is **driven at `accel_rate1_hz` (20 steps/s)**;
    - above `accel_cutoff2_hz` (15 clicks/s) it is **driven at `accel_rate2_hz` (40 steps/s)**;
    - driving stops 1/cutoff1 s after the last click or on a reversal;
    - the held-button repeat uses the same per-frame tick (default `repeat_hz` now 40).
  - All driven/repeated steps are **at most one per frame and channel**, fired from the flight loop (`tick_encoders`). Log: `ACCEL cw level 2 (clicks 18.3/s -> 40 steps/s)`, `… ended after N steps`, and `REPEAT …` instead of one ACT line per driven step.
  - Settings `accel_max`/`accel_slow_s`/`accel_fast_s` are replaced by `accel_cutoff1_hz`, `accel_cutoff2_hz`, `accel_rate1_hz` and `accel_rate2_hz`; profile overrides use the same names. 60 tests pass; the encoder tests simulate 60 fps frames with clicks at 4, 10 and 25 Hz.
  - **Lesson:** never send several commands in one frame to get speed; spread steps over frames.
- **2026-11-14:** **M2b verified in the sim** (`xp12_files/Log.txt`). The user reports acceleration working, both with the encoder and with fast clicking on a button bound to `cw`.
  - 53 level-1 and 4 level-2 bursts; 46 held-button repeats at 40 steps/s.
  - Measured click rates when spinning: 8–17 clicks/s, mostly 8–12, so level 2 (≥ 15/s) is rarely reached with this encoder.
  - **The encoder bounces a lot:** of 463 logged clicks, 59 were direction changes, including 27 isolated single reverse clicks (A B A) and 9 isolated pairs (A B B A) inside runs. The user raised `reverse_window_s` to 0.5 s and then 1 s to suppress them, which also blocks deliberate quick reversals for that long.
  - **Proposal:** a **confirmed-reversal** filter. Within a window, e.g. 0.3 s after a click, a reverse click only counts if the next click confirms it (N = 2 consecutive reverse clicks; the first is dropped). A single bounce is dropped without a long dead time, and a deliberate reversal costs one click.
- **2026-11-14:** **improvedTCA review** (the user's FlyWithLua script for the same encoder, the Thrustmaster TCA Quadrant Boeing AP knob: github.com/xpxop/improvedTCA, `lua/improvedTCA.lua`). Insights:
  1. **The TCA knob signals fast turning by holding the button down**: "Fast is detected via the button hold that the knob sends at higher turn speeds". The script switched to fast mode after a 0.1 s hold, firing every 0.05 s. **Our log confirms it:** while the user turned the encoder, `REPEAT` bursts (1–7 steps, after the 0.4 s repeat delay) are interleaved with single clicks. So for this encoder, the held button is the reliable speed signal and the click rate is not.
  2. Its click logic counted on **release**; a release that ends a hold is not a click. Same-direction bounce was handled with a floating average of 3 release intervals: clicks faster than average − 0.1 s were ignored. That lags when the speed changes, so it drops real clicks or lets bounces through, which explains why it "did not work very well". Our `debounce_s` has the same weakness.
  3. Direction changes within 0.5 s were ignored, like our `reverse_window_s`, with the same dead-time problem.
  4. Both designs were tuned by feel without raw timing data.
  - **Plan (proposed, waiting for the user's OK):**
    - **(a)** an encoder trace mode that logs every turn command begin/end with a high-resolution timestamp and frame number;
    - **(b)** the user records a few defined gestures with the TCA knob;
    - **(c)** the trace becomes a test fixture, and the filter is tuned by **replaying it in unit tests**;
    - **(d)** likely filter: held button = fast drive after a short hold delay; direction changes need confirmation (2 consecutive events or a pause); click rate levels stay for clean encoders; a named preset for the TCA knob.
- **2026-11-14:** The user approved the plan and the gestures. **Encoder trace built** (step 1; 60 tests pass, `./build.sh all` clean). No change in behaviour.
  - Setting `encoder_trace` (default off), toggle command `vrknob/encoder_trace` (menu "Encoder trace", with a checkmark) and `vrknob/encoder_mark` (menu "Encoder trace: mark").
  - Log lines:
    - `ENC <ms since plugin start> f=<frame> cw|ccw|cw2|ccw2 press`;
    - `… release held=<ms> frames=<n>`;
    - `ENC … MARK <n>`.

    These are logged for every turn command, regardless of lock or filter. Joystick buttons are sampled once per frame, so the frame number is the true resolution.
  - **Recording protocol (TCA knob on `vrknob/cw`/`ccw`, look at the heading bug):**
    1. Bind `vrknob/encoder_mark` to a spare button (or use the menu).
    2. Switch the trace on (menu "Encoder trace").
    3. Before each gesture press mark (MARK 1, 2, …), then do the gesture:
       1. slow cw, about 10 detents, about 1 per second;
       2. slow ccw, about 10 detents;
       3. medium cw, about 10 detents in 2–3 s;
       4. fast cw, about 10 detents as fast as you would really turn;
       5. fast ccw, about 10 detents;
       6. fast cw, then a deliberate reversal to ccw for a few detents;
       7. a few single detents cw and ccw with pauses.
    4. Switch the trace off and send `Log.txt`, with a note of the gesture order if it differs.
- **2026-11-15:** **TCA trace analysis** (`xp12_files/Log.txt`: 7 gestures in the requested order; gesture 5 = two fast ccw bursts with a slower part between).
  - **The sim ran at about 120 fps.** Every detent arrives as a press of **~50 ms (6 frames), sometimes 67 ms**; presses are never closer than 67 ms. So the TCA reports at most about 8 detents/s; our rate levels (≥ 8/15 clicks/s) are hardly reachable with it.
  - **Slow and medium turning is clean:**
    - slow cw: 9 presses for about 10 detents;
    - slow ccw: 12 presses;
    - medium cw: 9 presses, with gaps of 100–280 ms;
    - **no stray reverse presses at all** at these speeds.
  - **Bounce = an extra same-direction press 67–117 ms after the previous one in a slow sequence:**
    - gesture 1: 116 ms after a 984 ms gap;
    - gesture 2: a triple at the start (100 + 67 ms);
    - gesture 7: 67 ms after a 1952 ms gap.

    At medium speed real gaps are 100–150 ms, so a fixed debounce can't separate them; the ratio to the previous interval can (this is why the Lua floating average was the right idea but too slow to adapt).
  - **Fast turning collapses into one long press** (150–384 ms) instead of individual detents. The number of detents is lost; the hold duration is the only measure of the amount.
  - **At fast speed the direction is unreliable:**
    - gesture 4 (fast cw, about 10 detents) produced **one ccw press** of 150 ms;
    - gesture 5 (fast ccw) started with a stray cw press;
    - gesture 6 (fast cw) was a correct cw hold of 384 ms.

    This comes from the TCA itself (its quadrature decoding can't keep up). Software can't recover the direction of an isolated fast spin.
  - **Proposed TCA filter, simulated on the trace with Python:**
    - **relative bounce filter:** drop a same-direction press if it comes < 150 ms after the previous press **and** < 0.25 × the last accepted interval (∞ after a pause or reversal);
    - **hold = fast:** a press held longer than 130 ms drives the knob at 40 steps/s until released (normal pulses are 50–117 ms);
    - count on press.

    | Gesture | Steps after the filter | Dropped |
    | --- | --- | --- |
    | 1 | 8 cw | 1 |
    | 2 | 10 ccw | 2 |
    | 3 | 9 cw | 0 |
    | 4 | 2 ccw (wrong direction, from the hardware) | 0 |
    | 5 | 1 cw + 11 ccw | 0 |
    | 6 | 12 cw + 5 ccw | 0 |
    | 7 | 3 cw + 2 ccw | 1 |

    The trace becomes a replay fixture (`tests/fixtures/`, the user's own data) with these expectations. The thresholds become settings (`bounce_max_s`, `bounce_ratio`, `hold_fast_s`, `hold_rate_hz`) with an `encoder_preset` (`"default"` / `"tca_boeing"`). They replace `debounce_s`/`repeat_*`, so one per-frame tick handles holds from both encoders and plain buttons.
- **2026-11-15:** **TCA filter built** (user OK; 61 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - `EncoderFilter`:
    - relative bounce filter (`bounce_max_s`, `bounce_ratio`; reference interval reset after a pause > 1.5 s or a reversal);
    - reverse filter (`reverse_window_s`);
    - click-rate levels (unchanged);
    - hold = fast (`hold_fast_s`, `hold_rate_hz`; replaces `repeat_delay_s`/`repeat_hz`);
    - `debounce_s` removed.
  - `encoder_preset`: `"default"` (bounce off, reverse 0.05 s, hold 0.4 s) or `"tca_boeing"` (bounce 0.15 s / 0.25, reverse off, hold 0.13 s, 40 steps/s). The preset is applied first and explicit keys override it, wherever they are in the file. Profile overrides use the same key names.
  - **Replay test:** `tests/fixtures/tca_trace_2026-11-15.txt` (the user's trace, 46 presses) is replayed at 120 fps. Results:

    | Gesture | Steps | Dropped |
    | --- | --- | --- |
    | 1 | 8 cw | 1 |
    | 2 | 10 ccw | 2 |
    | 3 | 9 cw | 0 |
    | 4 | 2 ccw (hardware direction error) | 0 |
    | 5 | 1 cw + 10 ccw | 0 |
    | 6 | 11 cw + 5 ccw | 0 |
    | 7 | 3 cw + 2 ccw | 1 |

    This matches the Python simulation within the frame quantisation. The same trace with the default preset shows the problem: the bounces count, and a bounce even triggers click-rate acceleration (gesture 1: 11 steps).
  - Log: `HOLD cw at 40 steps/s` / `HOLD ended after N steps` (formerly REPEAT); dropped presses name `bounce` / `reverse` with the parameters.
- **2026-11-15:** **M2b closed.** TCA filter in the sim (`xp12_files/Log.txt`): the preset was active, 5 hold bursts and 274 actions, no errors. Slow and medium turning is fine. **Fast TCA spins remain poor, which the user attributes to the encoder hardware; this is accepted, no more workarounds** (the encoder will be replaced). The confirmed-reversal idea is dropped, since the trace showed no reverse bounces.
- **2026-11-15:** **Highlight as faint blue glass** (user request): the defaults change from focus 50 % / locked 80 % alpha to **focus `[0.55, 0.80, 1.0, 0.15]` / locked `[0.70, 0.90, 1.0, 0.22]`**, so the knob and its animation stay easy to see; locked is a little brighter and whiter. The highlight shell is double-sided, so the visible opacity is about 1 − (1 − a)²: about 28 % / 39 % now, versus 75 % / 96 % before. The user's existing `settings.json` holds the old values explicitly, so they must be edited or removed there. Both colours stay adjustable in `settings.json` (`[r, g, b, alpha]`, then reload).
- **2026-11-15:** **M2c plan (proposed).** Today hotspots, highlights and hide states are frozen at the pose sampled when the aircraft loaded, so moved levers, flipped covers and toggled visibility (yoke, popups) are not followed.
  - **M2c-1, live hotspots (core + plugin):**
    - Mark the parts whose chains depend on datarefs (rotate/translate/hide/show) or whose object has a hide dataref; the rest stays in the static BVH.
    - Each frame the plugin reads only the datarefs driving those parts. When a value changes, the core re-poses the affected parts (`evaluate_chain`) and refreshes their bounds and visibility. The resolver tests the static BVH plus the small dynamic set.
    - `CMND=` animation drivers are tracked with pass-through command handlers.
    - Tests: fixture OBJ with an animated manipulator; C172 throttle 0 ↔ 1 (the hotspot moves ~6 cm and the gaze must follow).
  - **M2c-2, animated highlights:** copy the part's ANIM chain (with keyframes, hide/show, the original datarefs) into its generated highlight OBJ around the un-posed triangles, so X-Plane animates the highlight exactly like the original, with no per-frame work. Inside it stays our variant dataref for the focus/locked colour. Test: the written OBJ parsed back and posed equals the source pose.
  - **M2c-3, in-sim test:**
    - throttle, mixture and flaps moved: highlight and gaze follow;
    - rocker switches and covers flipped;
    - hide/show yoke: yoke-mounted buttons appear and disappear;
    - G430 popups.
  - **Not included:** moving parts as gaze occluders stay frozen at the load pose (`moving_parts_occlude`, default off). Rebuilding the large scene BVH live can come later if needed.
- **2026-11-15:** **M2c built** (user OK; 66 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Core:** each `ControlPart` keeps its raw triangles per animation chain (`PartBatch`), its attachment transform, and `refs` (indices into `Cockpit::dynamic_refs`: every dataref/command in its chains plus its object's hide dataref).
    - Static parts go into the BVH as before. Dynamic parts are hit-tested from a small list (`dynamic_tris`) and re-posed by `update_dynamic(cockpit, model, values)` only when one of their inputs changed.
    - Controls get `visible`; hidden controls are neither direct hits nor cone picks.
    - Parts hidden at load are now kept (as hidden), so they can appear later.
  - **Highlights:** `highlight_groups()` + `make_obj8_animated()` write each part's raw triangles (inflated) inside a **copy of its ANIM chain** (keyframes, hide/show, `CMND=`, original datarefs; plus the attachment transform and object hide dataref), nested in our colour-variant blocks. X-Plane animates the highlight exactly like the original, with no per-frame work. `anim_op_text()` writes ANIM ops; round-trip tested.
  - **Plugin:**
    - per frame (while targeting), it reads the dynamic inputs through cached handles; `CMND=` states come from pass-through command handlers that return 1 (`before`);
    - it calls `update_dynamic()` before resolving;
    - the `GAZE` stats include `moving parts avg … us`; the load log has `moving parts: N dynamic parts driven by M datarefs/commands`.
  - **C172:**
    - 128 controls (6 hidden at the rest pose: yoke AP-disconnect and trim buttons, timer buttons, bobblehead drawer);
    - 19 dynamic parts driven by 21 inputs: throttle, mixture, flaps, elevator trim, parking brake, fuel selector, magnetos, doors, NAV/GPS toggle, yoke buttons;
    - 1,002 static + 522 dynamic hotspot triangles;
    - the throttle hotspot moves 9 cm from idle to full, and the gaze follows (test).
  - `obj8dump --controls` marks `HIDDEN` and `dynamic(…)`; `obj8dump --highlight N` prints a control's generated highlight OBJ.
  - **Open (verify in the sim):** do instanced objects animate from sim datarefs and `CMND=` like aircraft objects? The yoke buttons' highlights use both.
  - **Test protocol (C172, VR or desktop):**
    1. Copy the new `dist/VRKnob/` (back up profile edits). The log shows `moving parts: 19 dynamic parts …` and `overlay objects loaded: … highlights` (all should load).
    2. **Throttle, mixture, flaps:** look at the lever and move it with your hardware or the mouse. The light-blue highlight moves with it, and you can look at the new position and turn the encoder to move it further.
    3. **Yoke:** hide and show the yoke (click the yoke area or use its command). The AP disconnect and trim buttons on the yoke can be targeted only while it is visible, and their highlight moves with the yoke.
    4. **Elevator trim wheel, fuel selector, parking brake, doors:** the highlight follows.
    5. Look at one of the timer buttons (elapsed reset / start-stop): they exist only in the matching timer mode.
    6. Send `Log.txt` and any visual oddities: a highlight that doesn't follow, or one that sits in the wrong place.
- **2026-11-15:** User feedback on M2c: "moving works well, everything as expected", but the **highlight is not transparent**: it looks darker, you can't see through it, and in sunlight it is nearly white.
  - **Cause:** X-Plane 12 draws an object as an opaque lit surface unless it is marked as glass. Laminar's translucent C172 objects (`glass_inn/out.obj`) use the header directive `BLEND_GLASS`. Our highlights had none, so alpha only darkened them, and sunlight lit them up.
  - **Fix:** highlight objects now get `BLEND_GLASS` + `GLOBAL_specular 0` (`kGlassHeader`). New setting `highlight_blend` = `"glass"` (default) | `"plain"`, so both can be compared without a rebuild. Whether `BLEND_GLASS` works for plugin instances (not aircraft objects) is to be verified in the sim. 66 tests pass.
  - **Note:** the `Log.txt` that came with this feedback is **not from an M2c build**: no `moving parts:` line, `GAZE` without the moving-parts timing, 124 controls / 1,710 hotspot triangles as before M2c, and only the heading bug was operated. The log file is from 13:06; the M2c `dist/` was rebuilt at 13:22. The M2c behaviour therefore still needs a log from the current build.
- **2026-11-15:** **M2c verified in the sim** (`xp12_files/Log.txt`, current build):
  - `moving parts: 18 dynamic parts driven by 21 datarefs/commands (3 commands tracked, 0 not found)`;
  - 128 of 128 highlights loaded;
  - throttle operated 28×;
  - moving parts cost ≈ 50 µs per frame, resolve ≈ 30 µs.

  The user: "moving parts is working".
- **2026-11-15:** **No transparency for plugin instances.** With `BLEND_GLASS` X-Plane logs for every highlight: `I/OBJ: object …/c0.obj uses blend glass but is not set to glass lighting.` "Glass lighting" is a property of aircraft objects set by the `.acf` object flags (Laminar's glass objects have them). XPLMInstance objects can't get it and are always drawn in the opaque pass, so `glass` and `plain` look the same (confirmed by the user). The default goes back to `plain`, which avoids 128 log lines; `glass` stays as an option.
  - **Highlight styles that don't need blending (proposal):**
    - **(A) ring/outline:** a thin ring facing the viewer around the control, sized from its current bounds and placed each frame (it follows moving parts via the live bounds); locked = thicker or brighter. Never covers the knob.
    - **(B) mesh shell:** the current shell with an alpha-tested see-through grid texture (screen-door transparency); it keeps following animations by itself but may shimmer in VR.
    - **(C) corner brackets** around the control.
- **2026-11-15:** **Highlight styles A and B built** for comparison (user request; 68 tests pass, `./build.sh all` clean). New setting `highlight_style` = `"ring"` (default) | `"mesh"` | `"shell"`, plus `mesh_period_m` (0.006).
  - **Ring:**
    - one shared `ring.obj` with 24 sizes × focus/locked variants (`RingSizes`: radius 6 mm × 1.15^k up to about 15 cm, rounded up; width max(1.5 mm, 7 % r), locked twice as wide);
    - placed every frame at the front of the control's **current** bounds (so it follows moving parts through `update_dynamic`, which now also runs while a control is locked), facing the eye.
  - **Mesh:**
    - the animated shell (`highlight_groups`) with an **alpha-tested grid texture** (`mesh_png`, 64 px, 12 px lines; `ATTR_no_blend 0.5`), about 34 % covered;
    - UVs projected per triangle on its dominant plane (`ObjStyle::uv_period`), so the grid has a fixed spacing;
    - two objects per control (`c<i>.obj` / `c<i>L.obj` with `mesh_focus.png` / `mesh_locked.png`); the instance is swapped when the lock state changes.
  - **Shell:** unchanged (variants by instance dataref).
  - The overlay load is now a generic list; the log reports `overlay objects loaded: N of M (highlight style …)`.
- **2026-11-15:** **M2c closed.** Highlight styles compared in the sim (`xp12_files/Log.txt`: ring 2/2 objects, mesh 257/257 objects twice, no OBJ errors). User decision: **keep all three styles, `ring` stays the default** (already the default, no code change).
- **2026-11-15:** **M2d plan (proposed).** C172 findings:
  - the flap handle is a `drag_axis` with `ATTR_axis_detent_range` 0–0.333 / 0.333–0.666 / 0.666–1 (0/10/20/30°) and a lateral gate (`ATTR_axis_detented … laminar/c172/flap_side_shift`); today an encoder click moves it 5 %;
  - `Cessna_172SP_vrconfig.txt` has `BEGIN_MANIP` overrides: the magneto key with `HOLD_MANIP` (START is spring-loaded) and `DEG_PER_ACTION`, the fuel selector with `DEG_PER_ACTION 60`, the yoke with `YOKE_MANIP_TRANSLATE`, and 4 teleport hotspots.

  Planned:
  - **(1) Detents:** for manipulators with detent ranges, cw/ccw jump to the next / previous detent stop (range boundaries), e.g. flaps 0 → 10° → 20° → 30° per click. Setting `detent_steps` (default true), per-control override.
  - **(2) vrconfig hints:** parser for `*_vrconfig.txt` `BEGIN_MANIP … END_MANIP`. `HOLD_MANIP` on a two-command knob → `push` holds the first command (begin while held, end on release), e.g. hold push on the magneto key to crank in START while cw/ccw still step the key. `DEG_PER_ACTION`, `YOKE_MANIP_TRANSLATE` and the teleport hotspots are parsed but not used.
  - **(3) Remaining types:**
    - `drag_xy`: cw/ccw = x dataref, cw2/ccw2 = y dataref, 5 % steps or the wheel delta;
    - check every one of the 22 manipulator types for a defined mapping, with one unit test each (`command_axis`, `axis_switch_*`, `delta`, `radio`, `push` with continue, `noop`, …).
  - **Tests:** C172 flaps detent stepping; vrconfig parsing with the real file; HOLD_MANIP push on the magneto key.
- **2026-11-15:** **M2d built** (user OK; 74 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Detents:** `detent_stops()` = sorted unique boundaries of `ATTR_axis_detent_range`. `drag_axis` / `drag_axis_pix` / `drag_rotate` with ≥ 2 stops move to the next / previous stop per click. A single stop (the C172 trim wheel's `0 0`) is ignored.
    - Setting `detent_steps` (default true), per-control profile override `detent_steps`.
    - `plan_actions()` now takes `PlanOptions` (step, scale, detents, axis).
  - **vrconfig:** `core/vrconfig` parses `BEGIN_MANIP … HOLD_MANIP / DEG_PER_ACTION / YOKE_MANIP_TRANSLATE … END_MANIP` and counts teleport hotspots. `load_aircraft()` reads `<acf stem>_vrconfig.txt` (case-insensitive) into `AircraftModel::vrconfig`. Parts whose signature matches a `HOLD_MANIP` hint get `vr_hold`: on a two-command knob, **push holds the first command** (begin/end) while cw/ccw still step. C172: 3 hints (fuel selector, magneto key HOLD_MANIP, yoke), 4 teleport hotspots. The plugin logs `vrconfig: … hints (… HOLD_MANIP), … teleport hotspots`.
  - **All 22 manipulator types** now have a defined, tested behaviour:
    - `drag_xy`: cw/ccw = x dataref, cw2/ccw2 = y dataref;
    - `delta` and `radio` now also react to cw;
    - `noop` / `none`: nothing.
  - **Tests:** a table test over all 22 types; detent stepping (flaps-like, trim single stop, detents off); vrconfig parser; C172 real files (vrconfig 3 hints / 4 hotspots, magneto key push → `CommandBegin laminar/c172/ignition_up`, flaps cw 0 → 0.333 → 0.666); drag_xy both axes; `detent_steps` keys.
  - **Test protocol (C172):**
    1. Copy the new `dist/VRKnob/` (back up profile edits). The log shows `vrconfig: 3 manipulator hints (1 HOLD_MANIP), 4 teleport hotspots`.
    2. **Flaps:** look at the flap lever and click cw / ccw: one click per setting, 0 → 10 → 20 → 30° and back.
    3. **Magneto key:** cw / ccw step OFF / R / L / BOTH; at BOTH, **hold push**: the starter cranks (START) and the key springs back to BOTH on release.
    4. Optional: `"detent_steps": false` + reload: the flaps move in 5 % steps again.
- **2026-11-15:** **M2d verified in the sim** (user: everything tested works). Log: `vrconfig: 3 manipulator hints (1 HOLD_MANIP), 4 teleport hotspots`; flaps `cw`/`ccw` = 0 / 0.333 / 0.666 (and 5 % steps with `detent_steps: false`); magneto key stepped.
- **2026-11-15:** **M2e offline: Zibo 737-800 (`xp12_files/B737-800X/`, `b738.acf` and `b738_4k.acf`, identical for VRKnob).**
  - **Size:**
    - 69 attached objects;
    - 1,884 manipulators (1,424 `command`, 122 `command_switch_left_right`, 90 `axis_knob`, 66 `command_knob`, 34 `toggle`, 32 `drag_rotate`, 20 `drag_xy`, …);
    - vrconfig with 78 hints (many `HOLD_MANIP` spring switches: APU start, GPU, generators);
    - parse 5.4 s and cockpit build 0.8 s, both in a debug build (on the worker thread).
  - **Fixes from the analysis:**
    1. **Duplicate attachment:** `b738_cockpit.obj` is attached twice (obja 0 and 67, flags 4105 / 2057) and doubled every part. The same file at the same place is now used once, with a warning. Dynamic parts went from 1,476 to 738 and their triangles from 12,032 to 6,016.
    2. **Dynamic hit test:** a bounding-sphere prefilter per part instead of testing every triangle.
    3. **Knob classification:**
       - The Zibo builds radio and EFIS knobs as `command_switch_left_right` + `rotate_medium/large`. Non-button manipulators with a `rotate_*` cursor are now knobs (`part_kind(type, cursor)`).
       - **Concentric grouping:** knobs whose centres are closer than 1.25 × the larger radius overlap, so they form one knob (the Zibo stacks same-size cylinders). Same size **and** same cursor merges only when within 0.5 r, which avoids neighbouring audio-panel volume knobs. Drag levers never pair.
       - **Outer = larger `rotate_*` cursor** (large > medium > small), then radius.
       - Result: NAV/ADF standby, COM Mhz/khz, transponder, baro IN-HPA/baro, minimums/DH, bank angle/heading, N1 set, speed reference and IRS display are each one control.
    4. **Near geometry:** the captain's seat/armrest (0.26–0.42 m) and the HUD overhead unit (0.27 m) blocked the pedestal and the forward overhead from the pilot eye. New setting `occlusion_near_m` (0.35): scene geometry closer to the eye neither blocks nor catches the cross.
    5. **Scene filter by `_obj_flags`** (observed, undocumented): bit 1 = drawn in the inside view, bit 2 = glass lighting (translucent). Glass objects (incl. `738_cockpit_fuzz`, `display_tint`, `screen_dirt`) and, if the aircraft uses bit 1, exterior-only objects (wings, fuselage shell, pilot figures) are no longer occluders. C172: 109k → 82k scene triangles, same results, resolve 30 → 21 µs.
    6. **Late inputs:** dynamic datarefs/commands not found at load (xlua creates `laminar/B738/*` late) are looked up again every 2 s (`moving parts: N more inputs found …`).
  - **New tools:** `obj8dump --selftest` (aim from the pilot eye at every visible control) and `--explain N` (what the ray to control N hits).
  - **Self-test:**

    | | Before | After the fixes | Remaining misses |
    | --- | --- | --- | --- |
    | Zibo | 498 / 596 | **519 / 576 (90 %)** | 11 switches under closed guard covers (correct), doors/exits behind the pilot, FO oxygen, controls under floor panels, a few aft-pedestal controls behind the armrest |
    | C172 | 120 / 122 | 120 / 122 (unchanged) | |

  - **Zibo dynamic load:** 738 dynamic parts driven by 536 inputs, read every frame; per-frame cost to be measured in the sim.
  - **Open for the sim:** whether `CommandOnce` is enough for the Zibo's spring switches (`HOLD_MANIP`: push holds the first command; the direction may be "dn" for some, e.g. APU START).
  - **Test protocol (Zibo `b738.acf`):**
    1. Copy the new `dist/VRKnob/` (back up profile edits) and load the Zibo, cold and dark is fine. In the log:
       - `aircraft parsed in … ms`, `vrconfig: 78 manipulator hints (…)`;
       - `object ../b738_cockpit.obj is attached twice …`;
       - `cockpit built in … ms: 747 controls`;
       - `moving parts: 738 dynamic parts … (… not found yet)`, then `… more inputs found`;
       - `GAZE … resolve avg … moving parts avg …`.
    2. Look around (overhead, MCP, EFIS, pedestal radios, FMC, throttle quadrant): the highlight follows, with no sim stutter.
    3. **Concentric knobs:**
       - MCP heading: `cw` = bank angle (outer), `cw2` = heading (inner);
       - EFIS baro: `cw` = IN/HPA, `cw2` = baro;
       - COM: `cw` = MHz, `cw2` = kHz.

       If you'd rather have the inner knob on `cw` there, try `"concentric_primary": "inner"` or `"gazed"`.
    4. **Switches and covers:** flip a guarded switch's cover with `push`/`cw`, then the switch.
    5. **Spring switches:** GPU, APU start, generators: try `cw`/`ccw` and holding `push`; note which work.
    6. Send `Log.txt` and notes.
- **2026-11-15:** **M2e first sim test** (Zibo `b738_4k.acf`, `xp12_files/Log.txt`).
  - **No stutter.** Parse 1.9 s (worker), cockpit build 165 ms, **moving parts ≈ 20 µs per frame** for 536 inputs, resolve ≈ 30 µs. vrconfig in the sim: 76 hints (21 HOLD_MANIP), 10 teleport hotspots. 5 inputs were never found (probably absent in this Zibo version); their names are now logged.
  - **COM and EFIS baro concentric knobs work as expected.**
  - **MCP heading:** `cw` and `cw2` both moved the bank angle, whatever `concentric_primary` was, and the info window always showed "Bank Angle".
    - Cause: the control has 4 parts (old/new MCP variants: heading + bank angle twice). The second bank-angle part became "inner" because it has the same `rotate_large` cursor.
    - Fix: inner = the first knob with a **different function** (different signature); `gazed` compares by function too. Now primary = Bank Angle, secondary = AP Heading (Zibo test).
  - **Spring-loaded switches:**
    - GPU and generators only reacted to `push` (switch OFF), not to `cw`/`ccw`;
    - APU start only went OFF ↔ ON with `cw`/`ccw` (no START), and `push` = OFF;
    - Extinguisher circuit test only position 2 with `push`.

    The log shows that `cw`/`ccw` sent `CommandOnce` (begin + end in one frame), and the **Zibo's spring switches move only while the command is held**, which is why `push` (held `begin` … `end`) worked.
    - Fix, **held turns** (`held_turn_command()`): on `command_switch_up_down/left_right` without a rotate cursor (kind Switch) and on vrconfig `HOLD_MANIP` parts, a `cw`/`ccw` press holds its command until the input is released, like holding a mouse click; it bypasses the encoder filter and doesn't time out while held.
    - Encoder pulses (~50 ms) give a short hold; a normal button bound to `cw`/`ccw` holds as long as pressed.
    - Knobs (rotate cursor) keep single clicks and acceleration. The C172 rockers and magneto key use the same path (`cw` on the key at BOTH = START while held).
  - Log: `ACT … (held switch) -> begin …` / `ACT release … -> end …`. `cw2` on single controls now logs `no part for this input` instead of `profile binding`.
  - **Note:** the profile file name follows the `.acf`: `b738.json` and `b738_4k.json` are separate.
  - 76 tests pass, including new held-turn tests and Zibo checks (MCP roles, GPU/extinguisher held commands, COM knob not held).
- **2026-11-15:** **Zibo retest** (`xp12_files/Log.txt`). MCP heading on `cw2` works (`heading_up/dn`). Held switches work with `cw`/`ccw` (GPU, generators, APU start, extinguisher and fire test: `begin` … `end`), but the user finds holding through a 50 ms encoder pulse a workaround and asks for dedicated buttons instead.
  - **Crash to desktop** (`xp12_files/Log_CTD.txt`) on the first attempt ("resume last flight" with the Zibo). The log ends right after `VRKnob: user livery loaded` while X-Plane was loading. There is no crash report and nothing points at VRKnob: our worker thread only parses files (no XPLM calls), and the second attempt with a new flight worked. Treated as a Zibo / X-Plane issue (user's call); to be watched.
- **2026-11-15:** **Four buttons** (user design; 78 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - Commands `vrknob/push` (1: push/up), **`vrknob/pull`** (2: pull/down, Airbus naming), **`vrknob/push_left`** (3), **`vrknob/push_right`** (4); `vrknob/push2` stays as an older name of `pull`. Every button **holds** like a mouse click (begin on press, end on release).
  - **Mapping from the model** (`button_map()`):
    - up/down switches (and spring-loaded HOLD_MANIP knobs): up = push, down = pull;
    - left/right switches by command name (`lft`/`left` → left, `rgt`/`right` → right), even when spring-loaded;
    - single commands by name hints (`push`/`up` → push, `pull`/`dn`/`down` → pull, left/right);
    - dataref push/radio/delta/toggle parts: their own push behaviour;
    - **anything unclear fills the free buttons in the order 1, 2, 3, 4**;
    - knobs get no button.
  - Profile slots `push`, `pull`, `push_left`, `push_right` override each button (`"push2"` read as `"pull"`). The info window lists the four button actions.
  - `cw`/`ccw` on switches are single clicks again; holding through a turn is now the option `turn_holds_switches` (default false).
  - Tests: synthetic mapping (up/down, left/right by name, unclear in order, Airbus-style push/pull knob, toggle, overrides, profile keys); C172 (battery on/off, baro 29.92, magneto key HOLD_MANIP, heading bug none); Zibo (GPU up/down, extinguisher test left/right although HOLD_MANIP, APU START = pull).
- **2026-11-15:** **Four buttons verified** (Zibo, `xp12_files/Log.txt`): push 27×, pull 25×, push_left 11×, push_right 11×, all with matching releases, no errors. The user: everything works fine.
- **2026-11-15:** **User requests + proposal (waiting for OK): per-control customisation + axis input.**
  1. **Every input of every control assignable** (cw, ccw, cw2, ccw2, push, pull, push_left, push_right), with the found defaults as starting values; unassigned inputs are ignored.
     - Today the profile already accepts a binding for all 8 slots (command / dataref add-set-toggle / flip / none / default).
     - **Missing:** seeing the defaults. Proposal: the template `profiles/templates/<acf>.json` lists, per control, the **effective default of all 8 inputs** as ready-to-edit entries (`"_defaults": {"cw": {"command": …}, "pull": {"command": …}, …}`) plus the step. The user copies an entry, renames `_defaults` keys to real keys and edits them. Inputs without a default show `"none"`.
     - Optional later (M5): edit this in VR from the info window.
  2. **Axis input as an alternative to the encoders** (gamepad / joystick stick, self-centring): one axis drives cw/ccw, another cw2/ccw2.
     - Deflection beyond a deadzone → click rate linear from 0 to `max_rate_hz` (default 50) at 100 %; positive = cw, negative = ccw; per-axis `invert`.
     - The steps go through the same per-frame tick as acceleration and auto-repeat, so at most one step per frame: in VR at ~45 fps, 45 Hz is the practical maximum. Each step counts as an input for the lock and its timeout.
     - Reading: X-Plane exposes the calibrated axes as `sim/joystick/joystick_axis_values` (0..1, centre 0.5). The user sets the axis to "none" in X-Plane's joystick settings so it does nothing else.
     - **Learn command** `vrknob/axis_learn_turn` / `…_turn2`: the next axis moved far captures its index, so nobody needs to know axis numbers.
     - Settings `axis_turn` / `axis_turn2`: `index`, `invert`, `deadzone` (default 0.1), `max_rate_hz` (50), optional `expo` for finer control near the centre. Per-control overrides of `max_rate_hz`.
- **2026-11-15:** **Template defaults + axis input built** (user OK: linear with an expo option, both together; 82 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Template:** `profile_template(cockpit, model, …)` (moved to `actuator`) writes, per control, `"_defaults"` with the default binding of all 8 inputs (`default_binding_json()`):
    - commands → `{"command": …}`;
    - value knobs/levers → `{"dataref", "add": ±step, "min", "max"[, "wrap"]}`;
    - toggles → `set` / `toggle`;
    - detent levers and push-release datarefs → `"default"` + `"_<input>_note"`;
    - unused inputs → `"none"`.

    Tests: every default is itself a valid binding; the template still changes nothing. Zibo template: 747 controls.
  - **Axis input** (`core/axis`): `axis_rate(raw, settings, max_rate)` = deadzone, then linear/expo up to `max_rate_hz`, sign = direction, `invert`; `AxisStepper` paces steps (first step at once, one per frame, no backlog).
    - Settings `axis_turn` / `axis_turn2` `{index, invert, deadzone 0.1, max_rate_hz 50, expo 0}`; per-control `axis_max_rate_hz`.
    - Plugin: reads `sim/joystick/joystick_axis_values[index]` each frame (a missing axis counts as centred). Steps go to the locked / focused control as quiet inputs (lock + timeout like clicks). Log: `AXIS turn cw started (N steps/s)` / `ended after N steps`.
    - **Learn:** `vrknob/axis_learn_turn` / `…_turn2` (menu items) capture the axis that moves > 0.25 within 10 s and save its index into `settings.json` (`set_axis_index`, other keys kept; comments are lost). A warning is logged if the axis doesn't rest near the centre.
  - **Test protocol:**
    1. Copy the new `dist/VRKnob/` (back up profile edits). Look at `profiles/templates/b738_4k.json`: each control has `_defaults`; copy one entry into `profiles/b738_4k.json`, change e.g. `"pull"` to another command, reload, and check the info window and the effect.
    2. In X-Plane set a gamepad thumbstick axis to "none". **Plugins > VRKnob > Learn axis for cw/ccw**, move the stick: the log shows `AXIS learn axis_turn: axis N … saved`.
    3. Look at the heading bug / MCP heading and deflect the stick: slow near the centre, up to about 45 steps/s at full deflection; letting go stops it. Optionally a second axis for cw2/ccw2, `expo` 0.5, `invert`.
    4. Send `Log.txt`.
- **2026-11-15:** **Joystick axis input verified** (Zibo, `xp12_files/Log.txt`; the user: changes committed, no issues reported).
  - Learn worked for both channels: `axis_turn` = axis 26 and `axis_turn2` = axis 27, both resting at 0.50, saved into `settings.json`.
  - 91 axis turns (`turn` and `turn2`, both directions), 1 to 87 steps each. They locked the gazed control as an input (`LOCK #410 "Pilot HSI OBS"`, `LOCK #407 "Bank Angle"`) and unlocked on the timeout.
  - No errors; gaze resolve avg 23–35 µs, moving parts ~18–41 µs per frame.
  - Not exercised: the template `_defaults` in a real profile (`profile: none` in the log).
  - Note: the `started (N steps/s)` value is the rate at the first frame past the deadzone, so it is mostly 0–4; the peak rate isn't logged.
- **2026-11-15:** **Zibo example profile + smoke test built** (user OK; 83 tests pass, `./build.sh all` clean; not yet run in the sim).
  - **`profiles/b738_4k.json`** (shipped to `dist/VRKnob/profiles/`; copy to `b738.json` for `b738.acf`):
    - Six concentric knobs have a selector as the outer ring: MCP heading/bank angle, Capt/FO baro with IN/HPA, Capt/FO minimums with RADIO/BARO. In each, the value moves to `cw`/`ccw` and the selector to `cw2`/`ccw2`, keeping the model's directions.
    - The two grab handles are ignored, as an example.
    - Offline: 7 entries, 7 matched, 2 ignored, no warnings.
  - **`sim-tests/zibo_smoke.txt`:** ready; MCP heading 100 → 103 with 3 × `cw` (lock taken); bank angle 5 × `ccw2` → 0, 2 × `cw2` → 2 (lock released after the timeout); Capt baro 29.92 + 3 × `cw` → 29.95 (30.01 in hPa mode, both pass); logo light push on/off; `vrknob/toggle` off ignores input.
    - The script waits 120 s after `acf`; the Zibo needed ~53 s to the overlays.
    - Start values come from `dref set` on xlua datarefs (`mcp_hdg_dial` and `baro_sel_in_hg_pilot` have handlers, so they're writable), and on `logo_light`, which is written by its toggle manipulator.
  - Head poses come from the new `obj8dump --explain N` "aim pose" line: pilot eye in the CG frame plus psi/the to the control centre. The default head position matches the 2026-11-15 log (`-0.5151 1.3259 -15.6393`).
  - New test: `tests/test_profile.cpp` "shipped Zibo 737 profile and the zibo_smoke.txt aim poses". It checks the counts, that each pose resolves to the intended control, and the swapped commands.
  - Note from the Zibo scripts: the MCP heading command has its own "smart knob" speed-up when it is run again within 0.025 s. In VR, steps one frame apart (~22 ms at 45 fps) can trigger it (~8° per step). Watch for this with fast encoder or axis turns.
  - **Test protocol:**
    1. Copy the new `dist/VRKnob/` (it adds `profiles/b738_4k.json`; back up your own edits first).
    2. Desktop, from the X-Plane folder: `X-Plane.exe --script="Resources/plugins/VRKnob/sim-tests/zibo_smoke.txt"`. It loads the Zibo, runs the checks and quits (about 2.5 min). Failed `expect`s save `Expected ….png` in the X-Plane folder.
    3. Optional, in VR: MCP heading knob `cw` = heading and `cw2` = bank angle; same for the EFIS baro and minimums.
    4. Send `Log.txt`.
- **2026-11-15:** **Zibo smoke test passed: 15/15 `expect`s** (`xp12_files/Log.txt`). **M2e and Milestone 2 done.**
  - The profile loaded (`7 entries, 7 controls configured, 2 ignored`), and every scripted pose focused the intended control directly at angle 0.00:
    - MCP knob: `cw` ran the profile binding `heading_up`, 100 → 103;
    - bank angle: `ccw2` clamps at 0, then 2;
    - Capt baro: 29.92 → 29.95 (inHg mode);
    - logo light: push 0 → 1 → 0;
    - `vrknob/toggle` off: `INPUT push ignored`.
  - Lock and unlock timing as designed. All `dref set` start values were accepted.
  - Load: aircraft load started at 0:07 and VRKnob was ready at 0:50, so the 120 s wait has plenty of margin. Gaze resolve avg 28 µs.
- **2026-11-15:** **M5 plan proposed (waiting for OK).** M3 (eye tracking) is deferred: no eye-tracking headset available. M5 in four steps:
  - **M5a: UI base + settings page.**
    - A small immediate-mode UI (`core/ui`, sim-independent and unit-tested: layout, hit-testing, values) drawn in a modern XPLM window, VR-capable like the info window. Text via `XPLMDrawString`, boxes via `XPLMDrawTranslucentDarkBox`; coloured quads only if 2D window GL drawing shows in VR (checked first).
    - Large click targets for the controller laser; no keyboard needed.
    - The settings page is generated from the `settings_io.cpp` field table: numbers get −/+ buttons with a per-field step, booleans a toggle, choices cycle, colours a few presets plus RGBA steppers. Fields are grouped (targeting, lock, highlight, encoder, axis), each with a "default" button.
    - Changes apply live and are saved to `settings.json` (a generic key patch, extending `set_axis_index`).
    - Opened from the menu, by command `vrknob/settings`, or by a button in the info window.
  - **M5b: control editor (the profile editor in VR).**
    - "Edit" in the info window, or `vrknob/edit`, opens the editor for the locked or focused control. The editor stays on that control and keeps it highlighted while open; the encoders still drive it, so a change can be tried at once.
    - Options: ignore, invert, a new `swap` (exchanges cw/ccw ↔ cw2/ccw2, as used six times in the Zibo profile), step/step2, detent steps, `axis_max_rate_hz`, and encoder overrides.
    - Per input (8 slots), a binding picker cycles through: default, none, every command/dataref of the control's own parts (both directions), and "swap with cw2". Free-text command entry works with a keyboard (`XPLMTakeKeyboardFocus`), and the command is validated with `XPLMFindCommand`.
    - Saving writes the entry into `profiles/<acf>.json`, keyed by `match`/`label`; other entries are kept. A `.bak` is written once before the first change, because comments are lost. "Revert" removes the entry. The cockpit is rebuilt like `vrknob/reload`.
  - **M5c: feedback (optional):** a short sound on lock/unlock (FMOD via `XPLMPlayWaveOnBus`, SDK 4.0) with a volume setting and off by default.
  - **M5d: distribution:** release zip from `build.sh`, version number in the log/window, `profiles/community/` plus a contribution guide, and GitHub Actions (Linux build + tests, Windows cross build). macOS is deferred (needs an Apple SDK; nobody can test it).
  - Tests: core UI model and profile/settings writers on the host; each step has a sim protocol, and both smoke tests are rerun.
  - **Open questions for the user:** (1) is the UI used mainly in VR with the controller laser? (2) is binding by picker enough, with free-text commands only as an extra? (3) are sounds wanted at all? (4) is the repo on GitHub, and should CI and releases go there? (5) order M5a → b → c → d OK?
- **2026-11-15:** **M5 plan approved** with the user's answers:
  - (1) the editor must work in VR **and** on the desktop;
  - (2) picker plus optional free text is fine;
  - (3) **no sound: M5c dropped**;
  - (4) GitHub, CI and releases are handled by the user, so M5d shrinks to the release zip, version display and the community profiles folder/guide;
  - (5) order a → b → d.
- **2026-11-15:** **M5a settings window built** (87 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Core** (`core/settings_ui.{h,cpp}`):
    - One row per setting, with group, label, help line, kind (number / on-off / choice / colour preset / command button), step and range, and whether a change needs a rebuild.
    - Colours cycle through 7 presets, with a separate opacity row. The axis pages have learn buttons that run `vrknob/axis_learn_turn(2)`. Choosing an encoder preset sets its values.
    - The core also does the page layout (5 tabs: Targeting, Gaze, Display, Encoder, Axis; 640 × 390 px, rows 26 px high) and the click logic.
    - `merge_settings_text()` saves the settings while keeping keys VRKnob doesn't know.
    - Tests: every settings.json key has a row; stepping, clamping and snapping; toggles and cycling; presets; layout fits without overlaps; clicks, rebuild flags, tabs and learn buttons; saving.
  - **Plugin** (`xplane/src/settings_window.{h,cpp}`):
    - The window draws only text and translucent dark boxes. Hover shows in yellow and values that differ from the default in blue. The bottom line shows the hovered row's help.
    - Mouse wheel over a row steps its value. Opened by `vrknob/settings` or the menu item **Settings...**; in VR it is a VR window.
    - Changes apply at once; `settings.json` is written 1 s after the last click (`settings: saved …`). Every change is logged as `settings: <key> = <value> (settings window)`.
    - Rebuild settings (cockpit geometry, highlight, colours, cross; 11 rows plus 2 opacity rows) trigger the same rebuild as `vrknob/reload` 0.8 s after the last click, without re-reading the file. Switching off targeting or changing the mode releases the lock.
  - **Test protocol:**
    1. Copy the new `dist/VRKnob/`.
    2. **Desktop:** **Plugins > VRKnob > Settings...**
       - Click through all 5 tabs; hover rows and read the help line.
       - Change the lock timeout with `+` and with the mouse wheel. Lock a knob and check that the new timeout applies at once.
       - Highlight style `>` → mesh: the highlight changes within about a second.
       - Focus colour `>` → pale blue / green.
       - `default` resets a row. Check `settings.json` (values saved, other keys kept).
    3. **VR:** bind `vrknob/settings` to a button or use the menu. Point the controller laser at the window: hover (yellow) and clicks work, the text is readable, and the window can be moved.
    4. Axis page: "learn" button → move the stick → the axis number appears.
    5. Send `Log.txt`.
- **2026-11-15:** **M5a settings window verified** (user: "everything regarding the settings look very good and work"; `xp12_files/Log.txt`).
- **2026-11-15:** **Zibo right wiper report** (user: the R wiper knob doesn't react and doesn't get highlighted). Analysis, no code change yet:
  - **The model:**
    - `b738_cockpit.obj` has both wiper hotspots: right (`right_wiper_up/dn`, control #68) at x = −0.001 above the Engine 1 Starter, left (#69) at x = −0.075 above the APU switch. Both are `command_knob`, so they're turned with cw/ccw; the buttons do nothing on them.
    - The visible right knob (`738_cockpit_switch.obj`, TRIS 97416) is at the same place, and both objects are attached with offset 0. Hotspot and knob coincide, and the parser reads the triangles correctly.
  - **The log:**
    - Both wipers got focus, but only through the cone fallback, and focus flipped between them.
    - At both wiper locks the head direction was 3.0° from the right knob and 3.3° from the left one, i.e. exactly midway. The gaze ray hit the `738_cockpit_ovhd1.obj` panel there.
    - Over all 107 locks in the session there is no systematic aim bias (mean −0.2° yaw / +0.05° pitch; on the overhead 1–2° typical), so the wipers are the outlier.
    - From the user's head position, aiming at the right knob's centre gives a direct hit offline.
    - The axis turns in the log went to #69, the left wiper (`left_wiper` commands).
  - **Open:** where the user sees the right wiper knob. If it is not directly above the Engine 1 Starter knob, the Zibo draws it somewhere other than its hotspot, and a fix (e.g. a profile `offset` per control) would be needed. Otherwise it is an aiming / near-neighbour issue.
  - `obj8dump --gaze` now also prints the scene object the ray hits.
- **2026-11-15:** **Right wiper resolved by the user's check:** targeting and turning work. The real bug: the **mesh and shell highlights were missing** on that knob (the ring was fine).
- **2026-11-15:** **Mesh/shell highlight bug fixed** (89 tests pass, `./build.sh all` clean; sim check pending).
  - **Cause:** `anim_op_text()` wrote the copied ANIM numbers with `std::format("{}")`, which picks the shortest form. The right wiper's pivot x of −0.0008 became `-8e-04`, which X-Plane's OBJ parser doesn't read, so the highlight object was broken.
  - The ring has no copied animation, so it was unaffected. Roughly 140 of the Zibo's 951 hotspots have such tiny animation values (doors, TO/GA, clock buttons, …).
  - **Fix:** `num()` in `obj_writer.cpp` writes fixed-point with up to 6 decimals and trims trailing zeros.
  - **Tests:** unit test of the number format; Zibo test that the animation lines of every control's highlight are free of exponent notation.
  - Rule added to CLAUDE.md.
- **2026-11-15:** Highlights verified by the user (mesh/shell on the right wiper work). Go for M5b.
- **2026-11-15:** **M5b control editor built** (91 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **New profile key `swap`** (cw/ccw ↔ cw2/ccw2, applied before invert and bindings) in `plan_input` and `held_turn_command`; the info window shows `[swapped]`. The shipped Zibo profile now uses `swap` instead of six explicit command pairs (same behaviour; the profile test and `zibo_smoke.txt` still apply).
  - **Core** (`core/control_editor.{h,cpp}`, profile writers in `profile.cpp`):
    - `open_editor()` keys the entry like the template (control label + primary part's `match`). Per input it builds the choices: default (with what the model does), none, all 8 default bindings of the control, every command of every part, and anything typed in.
    - Three pages:
      - Inputs: 8 rows, `<` / `>` / default;
      - Options: ignore, invert, swap, step and step2 (ladder 0.001 … 100), detent steps (global / on / off), axis max steps/s;
      - Encoder: 9 overrides that start from the global value.
    - Actions: type command, undo changes, remove entry, close.
    - Profile writers: `parse_binding_text` / `binding_text` / `same_binding`, `profile_entry_text`, `config_is_default`, `upsert_profile_entry` (ordered JSON, replaces the entry with the same label + match + object, keeps its `_` notes, removes an entry that changes nothing, starts a new file if needed) and `remove_profile_entry`.
    - Tests: binding round trips; upsert into new and existing files (key order, notes, removal); the Zibo MCP knob editor (choices, layout of all pages, every option, encoder override, input cycling, typed command); the saved entry selects the control again and swap puts heading on `cw`; undo / remove.
  - **Plugin** (`xplane/src/editor_window.{h,cpp}`; drawing shared with the settings window in `ui_draw.cpp`):
    - `vrknob/edit` / **Plugins > VRKnob > Edit looked-at control...** opens the editor on the locked control, else the focused one, else the last focused one. Pressing it again closes it.
    - While open, the edited control is pinned as the focus (highlight, info window line `EDITING`, inputs go to it); the cross keeps showing the real gaze.
    - Every change applies to the live control(s) at once (log `EDIT "<label>": {entry json}`). It is saved 1 s after the last click (`profile: saved entry …`), with a one-time `.json.bak` of the old file. Changing `ignore` rebuilds the cockpit after saving.
    - Typed commands go through keyboard focus (Enter / numpad Enter = set, Esc = cancel, Backspace), are checked with `XPLMFindCommand`, and an unknown command is shown in the help line.
    - On an aircraft change a pending save is written to the old aircraft's profile first, and the editor closes.
  - **Test protocol (Zibo):**
    1. Copy the new `dist/VRKnob/`. It replaces `profiles/b738_4k.json` with the swap version; back up your own edits first.
    2. Look at the MCP heading knob, press `vrknob/edit` (bind it to a button), or use the menu.
       - The editor shows "Bank Angle (profile entry)", with swap on under Options.
       - Turn with the encoders while the editor is open: heading on `cw`.
       - Options → swap off: `cw` now moves the bank angle.
       - Swap on again.
    3. Inputs page: on `push`, click `>` through the choices (none, bank angle / heading commands). Then select `push` and use **type command** (keyboard) with `laminar/B738/autopilot/heading_sync` + Enter. Push the button: the heading bug syncs to the current heading.
    4. Encoder page: hold delay `+`. Options: step 2 on a command knob → 2 steps per click.
    5. Another control, e.g. a switch nobody uses: Options → ignore on → after about 1 s it can no longer be targeted (cockpit rebuilt).
    6. Close the editor. Check `profiles/b738_4k.json` (entries, notes kept) and `b738_4k.json.bak`. **Plugins > VRKnob > Reload**: the behaviour stays.
    7. VR: open the editor with the laser; check hover, clicks and that it stays readable. Send `Log.txt` + `profiles/b738_4k.json`.
- **2026-11-15:** **M5b control editor verified** (user: all requested tests performed, all working). The log has 6 editor openings, 66 edits and 28 profile saves; no unknown commands.
- **2026-11-15:** **User request: "Edit all controls for this aircraft..."** A menu item that opens a scrollable list of all found controls with their names. Per row, from the left: a reset-to-default button (only on customized controls), an edit button (opens the normal control editor), an ignore toggle, the name.
- **2026-11-15:** **Control list built** (92 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Core** (`control_editor.{h,cpp}`):
    - `ControlList` (scroll, filter, search) and `list_controls()`: sorted by label, case-insensitive. Filters: all / visible / customized / ignored; plus a substring search.
    - `control_list_page()`: 4 filter tabs; a "N–M of K controls" line with a search button; 16 rows of `[reset]` (only if customized) `[edit]` `[active|ignored]` name (new item kind `Text`: left-aligned, blue = customized, "(hidden)" marked); then page up / up / down / page down / close. 640 × 484 px.
    - `click_list()` (filters and scrolling itself; Edit / Reset / Ignore / Search / Close for the plugin), `scroll_list()`, `control_entry()` (current entry of a control; the editor uses it too).
    - Test: sorting, filters, search, reset button only when customized, ignore toggle, entry key, scroll limits, layout, page up, tab resets scroll.
    - Extra beyond the request: the filters and the search, because the Zibo has 751 controls.
  - **Plugin** (`xplane/src/list_window.{h,cpp}`):
    - Command `vrknob/edit_all` + menu item **Edit all controls for this aircraft...**; VR window like the others. Mouse wheel scrolls 3 rows; search typing filters live.
    - Edit opens the control editor for that control; it is then pinned and highlighted, which also helps to find it in the cockpit.
    - Ignore / reset go through the new `apply_entry()`: live apply, debounced save, rebuild for ignore. An open editor on the same control follows.
    - Pending saves are now a list, so several entries are written in one go.
  - **Test protocol (Zibo):**
    1. Copy `dist/VRKnob/`. **Plugins > VRKnob > Edit all controls for this aircraft...**
    2. Scroll (buttons, wheel), switch the filters, and search "wiper" (keyboard).
    3. **edit** on "Wipers": the editor opens and the knob is highlighted.
    4. **active → ignored** on a control: after about 1 s it can't be targeted; the reset button appears. **reset**: back to normal, and the entry is removed from `profiles/b738_4k.json`.
    5. **Customized** tab: shows the Zibo profile's 7 entries (the swaps and both grab handles).
    6. VR: laser clicks and readability. Send `Log.txt` + `profiles/b738_4k.json`.
- **2026-11-15:** **Control list verified** (user: "all working very nicely"). New requests:
  1. **ignore all** / **activate all** buttons that act on the controls currently in the list (e.g. only the 5 found by a search).
  2. **Grouping of controls** by panel / captain vs FO side / FMC etc.: what information is there, and what likely works for other aircraft too?
- **2026-11-15:** **Ignore all / activate all built** (93 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - The top line of the list now reads "N–M of K" | **ignore all** | **activate all** | **search**. Both buttons act on `list_controls()` (current tab + search) and only report controls whose state changes.
  - With more than 20 controls (`kListConfirmAbove`), the first click arms the button (yellow, "sure? N controls") and the second click acts; any other click disarms it.
  - Plugin: one quiet `apply_entry()` per control plus one log line `EDIT ignored|activated N controls (control list)`. The new `upsert_profile_entries()` saves them in a single parse/write; `upsert_profile_entry()` now uses it.
  - Test: a search with 2 controls (one click), already-ignored controls not repeated, the batch save, arming on 745 controls, disarm on another click.
  - Test protocol: search "wiper" → ignore all → both wipers ignored → activate all. "Customized" tab → activate all. "All" tab → ignore all asks "sure?" (don't confirm, or confirm and then activate all).
- **2026-11-15:** **Control grouping research** (new `obj8dump --groups`: per control the azimuth/elevation from the pilot eye and the visible object right behind it).
  - **Not usable:** the manipulator's own OBJ file. All Zibo hotspots are in `b738_cockpit.obj`, all C172 ones in `Cessna_172SP_cockpit.obj`.
  - **The visible object behind each control** (ray from the eye through the control, first scene object behind it):
    - C172: very good, because each instrument and radio is its own object: GNS 530 (18), GNS 430 (17), transponder (15), audio panel (12), S-TEC autopilot (9), ADF (5), DG, clock, altimeter, …
    - Zibo: medium. `ovhd1`, `ovhd2`, `pdstl`, `pdstl_efis`, `main`, `honeywell` (MCP), `radio`, `HUD_HGS_Panel`, `manual_gear`, `selcal`, … but `ovhd2` also contains both FMCs.
  - **Spatial clustering** (controls ≤ 6 cm apart, same object behind them): Zibo 139 clusters, 43 with ≥ 3 controls. They are real panels: FMC1 (70) and FMC2 (70) separately, MCP (21), CAPT EFIS (15), FO EFIS (14), IRS keypad (14), HUD keypad (18), Generators, Fuel pumps, Window heat, Captain / FO chrono, GPWS, MFD, audio panels (capt / FO / observer), radio panels. C172: 7 groups (GNS 530, GNS 430, transponder, lights, audio, autopilot).
  - **Names:** automatic from the most common label words, else the shared command token (fmc1, irs), else the object name. Mostly good (FMC1, EFIS CAPT, IRS Keypad, Fuel Tank, Window Heat, Captain Chrono, GPWS, Transponder Code), some weak (MCP → "Mode", C172 lights → "Located Light"). So users must be able to rename.
  - **Captain / centre / FO side:** from x (the vrconfig seats are at x = ±0.52 m in the Zibo; ±0.12 m around the centre line counts as centre) and from label/command words (capt, captain, pilot, fo, f/o, first officer, copilot, _1/_2). Reliable.
  - **Coarse area** (overhead / glareshield / main panel / pedestal / side) from the direction alone: fixed angle limits misplace some groups (engine starters → "glareshield", FMCs → "main panel"). It needs the cluster's own surface orientation or user correction.
  - **Proposal (waiting for the user):**
    - A "Groups" tab/mode in the list: group headers (area + side + name, e.g. "Pedestal · Captain · FMC1 (70)") that can be collapsed, with ignore all / activate all per group.
    - Groups computed at load (core, unit-tested, works for any aircraft).
    - Renaming and moving controls between groups in the profile (`"groups"` section) via the editor.

- **2026-11-15:** **Grouping approved** (user: go ahead as proposed; three-part header "Area | Side | Name").
- **2026-11-15:** **Control groups built** (96 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Core** (`core/groups.{h,cpp}`; computed at the end of `build_cockpit`, on the worker thread, ~17 ms in a debug build for the Zibo):
    - `compute_groups()`:
      - per control, a ray from the eye through the control finds the visible object behind it and that surface's normal (`RayHit` now carries the triangle index);
      - single-linkage clusters (≤ 6 cm, same object behind); groups of 1–2 join a group within 12 cm, else "Other" of their area/side;
      - area from the averaged surface normal turned to the eye: n.y < −0.35 Overhead; |n.x| > 0.6 Side; n.y > 0.55 Pedestal; else Glareshield (elevation > −14°) or Main panel; without a surface, from the elevation;
      - side from x vs max(0.08 m, 25 % of the eye's x offset);
      - name: label words (≥ max(2, n/3), at most 2, stop words removed), else the command token (fmc1), else the command folder (autopilot), else the object name;
      - sorted by area, side, name ("Other" last); duplicate titles get " 2".
    - `apply_groups()` applies renames (`Profile::group_names`, by automatic title) and per-control `group` overrides (a title or a new name, created in the control's own area/side). It drops empty groups and sorts members by label.
    - Profile: root `group_names`; per-control key `group` (parse and write); `set_group_name()` writer.
    - Zibo result: 62 groups, e.g. FMC1 (73) / FMC2 (70), Autopilot = MCP (47, incl. the old-MCP duplicates), CAPT EFIS / FO EFIS, IRS Keypad, Fuel Pump, Generator, Window Heat, Bleed, GPWS, Captain Chrono, MFD. Weak names: hidden MMR keypad and lights → object name.
    - C172 result: 18 groups (G430N1, G430N2, Transponder Code, Autopilot Follow, Audible = audio panel, ADF Frequency, …).
  - **List** (`control_editor`): 5th tab **Groups** (`ListFilter::Groups`, `list_rows()`).
    - Header row: `[open|close]` "Area | Side | Name (n, k ign.)" `[rename] [ignore all] [activate all]` (more than 20: second click; per-group arming).
    - Members are indented under open groups; a search opens all groups with matches.
    - `ListClick` carries group and text.
  - **Editor:** Options row **Group** cycles automatic → all groups → automatic and is stored as `group`.
  - **Plugin:**
    - Rename by keyboard in the list window (pre-filled; Enter = save, Esc = cancel; empty = automatic name). It applies at once (`apply_groups`) and writes `group_names` via the new `write_profile()` (shared with the entry saves, one-time `.bak`). Groups created by a control's `group` can't be renamed (log).
    - Group ignore/activate use the batch path.
    - `apply_entry()` regroups after edits.
  - `obj8dump --groups` now prints the computed groups.
  - Tests: C172 and Zibo partition (each control in exactly one group, unique titles) and the expected groups; rename; move by title and by new name; profile round trip with `group_names` + `group`; list view (headers, open, layout, search, group arming, rename); editor Group row.
  - **Test protocol (Zibo):**
    1. Copy `dist/VRKnob/`. **Edit all controls…** → **Groups** tab: about 62 headers ("Overhead | Captain | …" first).
    2. Open "Pedestal | Captain | FMC1": its keys are indented below.
    3. **rename** → type "CDU left" → Enter: the header changes and `profiles/b738_4k.json` gets `group_names`.
    4. **ignore all** on FMC2 → "sure? 70" → click again: the FMC2 keys can't be targeted any more. Then **activate all**.
    5. Search "efis" on the Groups tab: only the EFIS groups, opened.
    6. Editor of any control → Options → Group `>`: the control moves to that group in the list. `default` puts it back.
    7. Also test the top **ignore all / activate all** from the previous step (search "wiper"). VR: laser and readability. Send `Log.txt` + `profiles/b738_4k.json`.
- **2026-11-15:** **Groups and ignore/activate all tested in the sim: all working** (user). Observation: with all controls listed, VRKnob cost about 8–10 fps (PluginAdmin), and the cost grew with the number of listed controls.
- **2026-11-15:** **Control list frame cost fixed** (97 tests pass, `./build.sh all` clean; sim check pending).
  - **Cause:** the list page is rebuilt on every draw (needed: visibility and configs change at runtime). That rebuild:
    - sorted all controls with a comparator that made two lower-case copies of the labels per comparison;
    - filtered twice per page (rows + total);
    - built a JSON object per control in `config_is_default()` ("Customized" tab, reset buttons).
  - **Fix:**
    - allocation-free case-insensitive sort and search (`iless` / `icontains`);
    - one pass for rows + total (`rows_and_total`);
    - `config_is_default()` checks the fields directly, with a new test that keeps it consistent with the written entry for every field.
  - **Measured on the Zibo** (Linux release, 747 controls, ms per page; bench in the scratchpad, not tracked):

    | Tab | Before | After |
    | --- | --- | --- |
    | All | 1.22 | 0.10 |
    | Visible | 0.94 | 0.08 |
    | Customized | 0.15 | 0.006 |
    | Groups (all open) | 0.63 | 0.011 |

  - **Check:** PluginAdmin with the list open on "All" (Zibo) should show a cost close to the list being closed. If a few fps remain, the rest is drawing (about 60 strings + boxes per frame, independent of the list length); the next step would then be to draw fewer boxes.
- **2026-11-15:** **List frame cost confirmed gone** in the sim (user). M5d started.
- **2026-11-15:** **M5d distribution built** (98 tests pass, `./build.sh release` clean; not yet tested in the sim).
  - **Version display:**
    - `cmake/git_info.cmake` runs at every build and writes `vrknob_git.h` (`git describe --always --dirty`; only rewritten when it changes).
    - The plugin shows "0.1.0 (26f9b55-dirty)" in the start log line, the PluginAdmin description and a greyed-out last line of **Plugins > VRKnob**.
    - The version number itself stays `project(VERSION)` = 0.1.0 until the user picks the release number.
  - **Community profiles:**
    - The shipped profiles moved to `profiles/community/` (C172, Zibo; both with a `_tested` note). `profiles/<acf>.json` is now only the user's own file and is never shipped, so an update can't overwrite edits any more (before, copying `dist/` replaced the shipped example files).
    - Lookup: own file, else community (`profile_paths()` / `profile_to_load()` in core). The log says which: `profile community/b738_4k.json: loaded`.
    - The first edit in the sim starts the own file as a copy of the community one (logged). The community file is never written.
    - Contribution guide `profiles/community/README.md`: start from the sim, keep it small, file name = acf stem, `_about` + `_tested`, check the log, PR or issue, no aircraft content.
    - `profiles/README.md` explains both locations and the update behaviour.
  - **Release:**
    - `./build.sh release` = `all`, then `dist/VRKnob-<version>.zip` (`VRKnob/` with both `.xpl`, `README.md`, `THIRD_PARTY_NOTICES.txt` (nlohmann/json MIT), `profiles/README.md`, `profiles/community/`, `LICENSE` if present) and `dist/VRKnob-<version>-symbols.zip` (the pdb).
    - The zip is staged from an explicit list (no sim-tests, pdb, settings or generated files).
    - It warns when built from uncommitted changes or without a `LICENSE`.
    - Staging of `dist/VRKnob/profiles/` now matches (old example files there are removed).
  - New top-level `README.md` for users and the GitHub page: what it does, requirements, install/update, command table, profiles, troubleshooting, building.
  - Tests: `profile_to_load()` order (own > community > none). Test profiles now come from `profiles/community/`.
  - **Test protocol:**
    1. Rename your installed `Resources/plugins/VRKnob` to `VRKnob_old` (it keeps your settings and profiles). Unzip `dist/VRKnob-0.1.0.zip` into `Resources/plugins/`.
    2. PluginAdmin: the VRKnob description starts with "VRKnob 0.1.0 (…)". **Plugins > VRKnob**: greyed-out last line with the version. Log: `VRKnob: version 0.1.0 (…) starting`.
    3. Zibo: the log shows `profile community/b738_4k.json: loaded` (5 swaps, 2 ignored); MCP heading is on `cw`.
    4. Change one control in the editor: the log shows `profile: b738_4k.json starts as a copy of community/b738_4k.json`. `profiles/b738_4k.json` holds the swaps plus your change; after a reload, `profile b738_4k.json: loaded`.
    5. Copy back your own `profiles/*.json` and `settings.json` from `VRKnob_old` (or keep the old folder and copy only the new `win_x64/VRKnob.xpl`, `profiles/community/` and the READMEs over it). Your old `profiles/b738_4k.json` and `Cessna_172SP.json` then count as your own profiles.
    6. Send `Log.txt`.
- **2026-11-15:** **M5d tested in the sim: works** (user; log of the 0.1.0 build).
  - `version 0.1.0 (26f9b55-dirty) starting`;
  - `profile community/b738_4k.json: loaded` (7 entries, 2 ignored);
  - the first edit logged `b738_4k.json starts as a copy of community/b738_4k.json`, then saved to the own file.
  - The user set the version to **1.0.0** (`f572797`).
- **2026-11-15:** **Licence question** (no `LICENSE` yet).
  - Recommendation: **MIT**. It is the same as the only bundled dependency (nlohmann/json) and the X-Plane SDK licence is permissive, so there are no compatibility issues. It lets aircraft developers ship VRKnob profiles or bundle the plugin, and it has the least friction for profile contributions.
  - Alternatives: GPL-3.0 (forks must stay open source); MPL-2.0 (changed VRKnob files must stay open, combining is free).
  - Whichever is chosen, contributions (including community profiles) are accepted under it ("inbound = outbound" line in the contribution guide).
- **2026-11-15:** **Licence on hold** (user). New issue: **ToLiss A321** (`xp12_files/ToLissA321_V1p8/`, `a321.acf`) "has lots of hidden controls". Offline analysis (no ToLiss `Log.txt` yet):
  - **Manipulators:** only `cockpit_INN.obj` has manipulators (201; the other 52 objects are visual only). VRKnob builds 152 controls (121 visible). They cover rotaries, sliders, the FCU knobs (turn only), ACPs, RMPs, seats, tiller, sidesticks and windows. Self-test: 114/121 picked.
  - **Hidden controls are correct:** the 31 hidden ones are aircraft options (CPDLC, LR/XLR fuel panel, old IRS panel, RMP3, gravity gear, paper stack). `1-sim/vrManipsVisible` (75 hide ANIMs) and `1-sim/fus` are not real datarefs (read as 0, never hide); `ckpt/panelsCheck` only rotates panels.
  - **The real gap: all pushbuttons are invisible to VRKnob.** Overhead, FCU push/pull, ECAM control panel, MCDU, glareshield and pedestal buttons have no OBJ manipulator. They are `ATTR_cockpit` geometry (215 blocks): X-Plane turns a click on it into a 2D panel pixel (`sim/graphics/view/click_3d_x/y_pixels`), and the ToLiss plugin hit-tests that in its compiled code. The 3D panel only has 5 big `gen_trigger` regions (EFB, IACP → `AirbusFBW/EFBTrigger`, `IACPTrigger`). There is no click API to emulate.
  - **What exists to build on:**
    - ToLiss creates about 2,300 commands and datarefs: `toliss_airbus/aircondcommands/Pack1Toggle`, `…/lightcommands/…`, `…/eleccommands/…`, and `AirbusFBW/PushAltitude|PullAltitude|PushHDGSel|PullHDGSel|PushSPDSel|PullSPDSel|PushVSSel|PullVSSel`, …
    - The visual parts animate with `ckpt/pushbutton/N`, `ckpt/oh/…/anim` and cover datarefs (348 distinct `ckpt/` datarefs in `knobs.obj` / `lamps.obj`).
  - **Possible ways forward (proposed to the user):**
    1. FCU push/pull via a ToLiss community profile (bindings on the existing FCU knob controls). This works with today's code.
    2. New feature **"added controls"**: look at a spot and choose "Add control here". VRKnob puts a target at the gaze hit point on the panel surface and opens the editor; you name it and bind push/pull/turn to commands. It is stored in the profile (`"add": {"at": [x,y,z], "radius": r}`). This is general for every aircraft whose plugin handles clicks itself.
    3. Possibly seed candidate positions from the animated visual parts without a manipulator, so they can be picked in the list instead of placed by gaze.
- **2026-11-16:** User chose "added controls + profile". Symptom (user): ADIRS knobs etc. listed as "(hidden)"; the editor's ring sits on the knob, but looking at it highlights nothing; pushbuttons never highlight.
  - **Cause:** `1-sim/…`, `anim/…` and `ckpt/…` are real SASL datarefs, not exporter junk. `1-sim/vrManipsVisible` is 1 in VR and hides 75 of the 201 manipulators (ToLiss handles VR clicks itself). Offline with that value: 21 of 152 controls visible. This is presumed; a snapshot will confirm it.
  - The occlusion scene was built once with the load-time values. SASL datarefs created later stayed at 0 for the scene: for ToLiss, `ObjectKill`, `SpecialCabinKillArray`, `ObjectInhibit` and the panel-variant datarefs could leave wrong panel geometry in the scene.
- **2026-11-16:** **Plugin-driven cockpits built** (102 tests pass, `./build.sh all` clean; not yet tested in the sim).
  - **Diagnostics snapshot:**
    - Command `vrknob/snapshot` (menu **Write diagnostics snapshot**) writes `diagnostics/<acf>_<time>.txt`: version, acf, head pose, the values of all referenced datarefs, and the missing ones (`core/snapshot.{h,cpp}`).
    - `obj8dump <acf> --snapshot <file>` rebuilds with those values; the head pose becomes `--gaze`.
    - `full_version()` moved to `xplane/src/log.{h,cpp}`.
  - **Profile `dataref_values`** (root): VRKnob uses these values instead of the sim's (build, `update_dynamic`, scene check). Logged at load.
  - **Scene refresh:**
    - `Cockpit::scene_chains` (object, chain, visibility at build, nearby triangles) and `scene_refs`. A chain is hideable when it has hide/show ops or its object has a hide dataref. Hidden objects' chains are now recorded too (previously skipped).
    - `scene_visibility_changes()` returns how many nearby triangles changed visibility.
    - The plugin checks every 2 s and rebuilds when ≥ 200 triangles changed in two consecutive checks, at most every 30 s and not while locked or editing. Log: `scene: N triangles … changed visibility …: rebuilding`.
    - Annunciator lamps (C172 `bus_volts` 118 tris, Zibo warnings) stay under the threshold.
  - **Added controls** (`"add": {"at": [x, y, z], "radius": r}` + `label`; implied match `"added"`):
    - One part without manipulator (`object = manip = -1`, kind Push, an icosphere of 80 hotspot triangles), appended after the manipulator controls; static, visible, a normal gaze target.
    - `part_manip()` gives an empty manipulator, so they do nothing by default; bindings work as usual.
    - Highlight: the sphere, inflated, without a chain. Not in the template. Upsert keeps them even with a default config; `same_key` treats an entry with `add` as match `added`. Positions are rounded to 0.1 mm.
    - New setting `added_control_radius_m` (0.012 m; settings window, Gaze tab).
    - Plugin:
      - `vrknob/add_control` (menu **Add control where I look...**): the gaze ray (past `occlusion_near_m`) meets the scene, or else the gazed hotspot. It writes the entry "Added N" at once, rebuilds, then opens the editor on it.
      - Editor for added controls: header "(added control)" + **rename** (keyboard; the label is the identity: remove + write under the new label, rebuild, reopen), **delete control** (removes the entry, rebuilds).
  - **ToLiss community profile** `profiles/community/a321.json` (+ identical `a321_StdDef.json`, same cockpit OBJ):
    - `dataref_values` `1-sim/vrManipsVisible: 0`;
    - FCU SPD/HDG/ALT/VS: turn = `sim/autopilot/airspeed_up/down`, `heading_up/down`, `altitude_up/down`, `vertical_speed_up/down`; push/pull = `AirbusFBW/Push…/Pull…` (SPDSel, HDGSel, Altitude, VSSel);
    - baro `step` 0.01 inHg (model: 0.5);
    - ND range/mode and the ADIRS selectors `step` 1.
    - Offline in the simulated VR state: 121/152 visible, 13 entries → 16 controls, no warnings.
  - Tests: snapshot round trip; scene check + `dataref_values` (C172); added controls (parse, gaze pick, bindings, highlight, template, upsert/remove, editor); every community profile parses without warnings.
  - **Test protocol (ToLiss A321, VR):**
    1. Install `dist/VRKnob/`. If there is an own `profiles/a321.json`, rename it so that the community profile loads. Load the A321.
    2. Log: `profile community/a321.json: loaded`, `VRKnob uses 1-sim/vrManipsVisible = 0 (dataref_values)`. Possibly `scene: … rebuilding` a few seconds after the load.
    3. Look at the ADIRS knobs, a wiper knob, the ND range knob and the FCU knobs: they highlight. ADIRS / ND go one position per click. FCU: turn changes SPD/HDG/ALT/VS, push = managed, pull = selected. Baro in small steps.
    4. Look at a knob that doesn't react and run **Write diagnostics snapshot**.
    5. Look at the PACK 1 pushbutton and choose **Add control where I look...**: the editor opens for "Added 1". **rename** → "PACK 1". Select `push`, **type command** → `toliss_airbus/aircondcommands/Pack1Toggle`. Close, look at it, press push: PACK 1 toggles.
    6. **Edit all controls**: "PACK 1" is listed. Reopen its editor and check that **delete control** works (then add it again if you want).
    7. Desktop (no VR): the knobs still work.
    8. Zibo or C172: no `scene: … rebuilding` loops in the log; smoke tests still pass.
    9. Send `Log.txt`, the snapshot from `diagnostics/` and `profiles/a321.json`.
- **2026-11-16:** **ToLiss tested in VR (user): all controls from the community profile work.** "Add control where I look" works: "Added 1" with push/pull = `toliss_airbus/lightcommands/LLandLightUp/Down`.
  - Rename bug: the new name was checked as a command ("unknown command \"Landing Light L\"").
  - Wishes: autocomplete or paste for commands; the cross often disappears behind Airbus buttons. The user proposed a distance setting.
- **2026-11-16:** **Rename fix, paste, cross offset** (102 tests pass, `./build.sh all` clean; sim check pending).
  - **Rename bug cause:** `XPLMTakeKeyboardFocus(nullptr)` calls the window's key callback with `losing` at once. That handler cleared `renaming_` before `finish_typing()` read it, so the text went down the command path. `finish_typing()` now reads the mode first.
  - **Paste:** Ctrl+V in every text field (editor command / name, list search / group rename) via the Windows clipboard (`xplane/src/clipboard.{h,cpp}`, user32). First line, printable ASCII, trimmed; Linux shows "paste: Windows only".
    - Autocomplete left out: XPLM can't list the commands that exist, so it could only offer the few commands in the aircraft's OBJs.
  - **Cross:** the setting already existed (Display > **Cross offset (m)**, `cross_surface_offset_m`, 0.01 m). Its maximum is raised from 0.05 to 0.10 m, with clearer help. Airbus pushbutton caps stick out further than knob faces and, as moving parts, are not in the occlusion scene, so the cross ends up behind them. Suggest 0.03–0.04 m.
  - **Test:**
    1. Added control → **rename** → type a name → Enter: the editor reopens under the new name (log `EDIT added control "Added 1" renamed to …`).
    2. Copy `toliss_airbus/lightcommands/LLandLightUp` on the desktop; in the editor **type command**, Ctrl+V, Enter.
    3. Settings > Display > Cross offset 0.03: the cross stays visible on the Airbus buttons.
- **2026-11-16:** **Rename and paste work** (user). Cross offset helps only a bit; on the overhead even 0.1 m is not enough. The user added BAT 1, MODE SEL and ENG 1 PUMP (roughly one plane): BAT 1 shows neither cross nor highlight, the other two work. The user chose the **MIT licence**, added the remote `https://github.com/xpxop/VRKnob.git`, and asked Claude to push from now on.
- **2026-11-16:** **static_datarefs** (103 tests pass, `./build.sh all` clean; sim check pending).
  - **Cause:** in the ToLiss, `ckpt/panelsCheck` (a panel rotation, 0 in flight) moves nearly all panels (313k nearby triangles), so they counted as moving and stayed out of the occlusion scene.
    - The gaze passed through the panels: BAT 1 was placed on `walls_outer.obj` at 0.994 m; the real panel is at 0.664 m.
    - MODE SEL / ENG 1 PUMP were placed about 1 cm behind the button faces.
  - **Fix:**
    - Profile root key `static_datarefs` (array of names): geometry moved only by these datarefs joins the scene, posed at the build value (`chain_moves(…, fixed)`).
    - `Cockpit::static_refs`/`static_ref_values`/`static_ref_tris`; `scene_visibility_changes()` adds a static dataref's triangles when its value changed, so the plugin rebuilds.
    - `Cockpit::moving_tris` (nearby triangles left out as moving, by dataref) is printed by `obj8dump --controls` ("moving geometry near the pilot …") to find candidates.
    - Zibo/C172: the top entries are yokes, correctly left out.
  - ToLiss community profiles: `"static_datarefs": ["ckpt/panelsCheck"]`. Offline: the BAT 1 ray now stops at 0.664 m (lamps.obj); self-test unchanged at 114/121; scene 329,893 triangles.
  - Test: C172, a dataref that alone moves geometry joins the scene; a value change counts as a scene change; parse warnings.
  - **MIT licence:** `LICENSE` (Copyright (c) 2026 xpxop), staged in `dist/VRKnob/` and the release zip; licence section in README.md; the contribution guide points to github.com/xpxop/VRKnob, and contributions are accepted under MIT.
  - **Git:** remote `origin` = https://github.com/xpxop/VRKnob.git. Claude now commits and pushes.
  - **Test (ToLiss, VR):**
    1. BAT 1 in your `profiles/a321.json` sits behind the panel: open its editor (Edit all controls) → **delete control**, look at BAT 1 → **Add control where I look...**, rename, bind `toliss_airbus/eleccommands/Bat1Toggle`. Or delete the entry in the file.
    2. Your own `profiles/a321.json` was copied from the old community profile: add `"static_datarefs": ["ckpt/panelsCheck"],` at the top level, as in `profiles/community/a321.json`.
    3. Overhead, FCU, pedestal: the cross stays visible (offset 0.01–0.02 should be enough now), and highlights show.
- **2026-11-20:** **ToLiss works "pretty well"** (user, VR; no new log). The user set the version to 1.0.1 and asked for a release.
  - ToLiss community profiles: `_tested` updated.
  - Release **v1.0.1**: `./build.sh release` → `VRKnob-1.0.1.zip` + `VRKnob-1.0.1-symbols.zip`; annotated tag `v1.0.1` pushed; GitHub release created by Claude on the user's request (both zips attached).
- **2026-11-20:** **Profile identity** (user: `.acf` names aren't unique). The SDK has no aircraft ID (only `XPLMGetNthAircraftModel`: file name and path; the Mode-S ID is random). Every `.acf` has `acf/_studio`, `_author`, `_name` (C172: Laminar Research / Laminar Research - dmax3d.com; Zibo: Laminar Research modified by Zibo and Twkster / Alex Unruh; ToLiss: ToLiss / Gliding Kiwi).
  - `Acf::identity`; profile root key `"aircraft": {studio, author, name}`; studio + author must match (case-insensitive, trimmed; empty profile field = any), `name` is informational, so aircraft updates that rename it don't break profiles.
  - `choose_profile()` (core/profile): candidates `<stem>.json` and `<stem> (<…>).json`; own before community; matching before legacy (no `aircraft`, still used for any aircraft with that file name and upgraded on the next save); other aircraft skipped and logged. A second aircraft's own file: `<stem> (<studio>).json` (then ` 2`, ` 3`). Replaces `profile_paths()` / `profile_to_load()`.
  - Every profile write adds/updates `aircraft` (`set_profile_aircraft`); templates carry it; the four community profiles have it (test checks them against the `.acf` files in `xp12_files/`); obj8dump prints the identity and warns if `--profile` is for another aircraft.
  - Plugin: log line `aircraft: "…" by studio / author`; greyed menu line **Profile: <file>**.
  - 106 tests pass; `./build.sh all` clean. Released as **v1.0.2** (tag + GitHub release).
- **2026-11-27:** **VR controller pointing evaluated** (user request): plan and effort as candidate M6 in §8 "Later milestones". The SDK API has no controller access; Step 0 (`vrprobe`, dataref enumeration) decides between Path A (≈ 3–5 days) and Path B (OpenXR layer, ≈ 2–3 weeks, shared with M3). Not decided.
- **2026-11-27:** **No controller positions in X-Plane** (user: dataref plugin in the sim + developer.x-plane.com/datarefs). Touch buttons/axes are freely bindable. Path A dropped; Path C works today; pointing only via Path B (OpenXR layer), to be decided together with M3.
- **2026-11-27:** **Path C confirmed** (user): the Touch thumbsticks are in the joystick axis list, and X-Plane can bind `vrknob/*` commands to axes. README: new section "VR controllers". Decision: controller pointing (Path B) waits for M3; the user's eye-tracking headset arrives soon.
- **2026-11-28:** **OpenXR layer Step 1** (branch `openxr`; 117 tests pass, `./build.sh all` clean; sim test pending).
  - **Activation:** in the user's Log.txt VRKnob starts (line 164) before X-Plane creates its OpenXR instance (line 452), and the loader reads `XR_API_LAYER_PATH` / `XR_ENABLE_API_LAYERS` with `GetEnvironmentVariableW`. So the plugin enables the layer as an explicit layer for X-Plane only: no registry, no installer, other VR apps are unaffected. (The loader also reads implicit layers from HKCU unless the process is elevated: a fallback if the order ever differs.) The runtime (VDXR 1.1.0) already offers `XR_EXT_eye_gaze_interaction`.
  - **Layer** (`xrlayer/`): own action set + pose action on both aim poses, added to X-Plane's bindings, attach and sync; poses located in VIEW space at `xrWaitFrame`'s predicted display time; status/flags/profiles exported through `vrknob_xr_get_state()`; log `openxr/VRKnob_xr.log`. Any rejected addition → the app's original call, the layer disables itself.
  - **Plugin:** settings `xr_layer` (restart) and `xr_pointers` (new "VR" tab); `pointer_ray()` (core, unit-tested against `gaze_ray`); a green cross per controller where it points (scene/hotspot hit), `POINT left/right #id "label"` on change; `vrknob/xr_mark` (menu "VR controllers: log where they point") logs head pose, both poses in view space, rays, scene hit and target; log line `XR layer: …` on every status change.
  - **Tests:** pose math (`test_xr.cpp`); layer against a fake loader/runtime (`test_xr_layer.cpp`: bindings 1→3, sets 1→2, poses, session/instance cleanup, rejected bindings / attach → app calls unchanged + disabled, pass-through outside X-Plane).
  - Release staging: `openxr/VRKnob_xr.dll` + manifest in the zip, `VRKnob_xr.pdb` in the symbols zip. Third-party notice for the OpenXR headers.
  - **Test (user, Windows, VR, C172):**
    1. Copy `dist/VRKnob/` (new folder `openxr/`). Start X-Plane, go to VR.
    2. `Log.txt`:
       - `VRKnob: OpenXR layer: enabled (…)`;
       - X-Plane's `2 OpenXR API layer(s) active:` including `XR_APILAYER_VRKNOB_input`;
       - `VRKnob: XR layer: instance attached running runtime "VirtualDesktopXR", profiles [...]: attached; …`.
    3. X-Plane's controllers must work as before (laser, clicks, knob twist, teleport, menus).
    4. Point each controller around the panel: a green cross should sit where X-Plane's laser meets the panel and follow it smoothly. The log shows `POINT right #… "label"` as it moves over controls.
    5. Calibration: aim the right laser at the heading knob, the OBS knob and a switch, and press `vrknob/xr_mark` (bind it to a joystick button) once per control. Then do the same with the left controller.
    6. Send `Log.txt` and `<plugin>/openxr/VRKnob_xr.log`. If the cross is offset from the laser, say roughly how far and in which direction.
- **2026-11-28:** **OpenXR layer Step 1 verified** (user, VR, C172, VDXR 1.1.0; `xp12_files/Log.txt`, `VRKnob_xr.log`).
  - X-Plane lists `2 OpenXR API layer(s) active` with `XR_APILAYER_VRKNOB_input`, so enabling it from `XPluginStart` works. Status reached `instance attached running`.
  - X-Plane's controllers work as before. **The crosses sit exactly where X-Plane's laser points**, so the aim pose is X-Plane's laser and the `pilots_head_*` composition (incl. `phi`) is right; no calibration needed.
  - Aim bindings went into touch, index, vive and microsoft; `ext/hand_interaction_ext`, `hp/mixed_reality_controller` and `varjo/xr-4_controller` fail with `XR_ERROR_PATH_UNSUPPORTED` for X-Plane's own bindings too (X-Plane logs "Runtime will not accept interaction profile"), so harmless.
  - 15 `XR MARK`s: rays hit the aimed knobs (heading bug, DG, OBS1, fuel pump) at 0.25–0.42 m from the hand; "no pose" for a controller lying idle.
  - Log cleanup: no `POINT … none` lines (≈ 700 POINT lines in 13 min, most of them the laser crossing gaps); the plugin's `XR layer:` line no longer repeats the truncated profile list; the layer says when a profile is unsupported by the runtime itself.
- **2026-11-28:** **OpenXR layer Step 2: per-hand targeting** (branch `openxr`; 118 tests pass, `./build.sh all` clean; sim test pending).
  - **Sources:** `Controller::Impl::Source` holds everything that was gaze-only: focus, ray, resolver, lock, encoder filters, held turns, pressed pushes/buttons, axis steppers, highlight/ring/cross instances. Three sources: gaze, left, right; each works on its own control at the same time. A control shown by two sources gets one highlight (the locked one wins).
  - **Hands:** focus = what the laser points at (resolved after the moving parts are posed); `LockKind::Controller` locks are always-on (no `vrknob/hold`) and follow `xr_pointers` instead of `enabled`, so gaze targeting can be off while the hands work. A hand that loses tracking keeps its lock until the timeout.
  - **Commands:** `vrknob/left/{cw,ccw,cw2,ccw2,push,pull,push_left,push_right}` and the same for `right` (no menu items, like the gaze inputs). Learn commands `vrknob/{left,right}/axis_learn_turn(2)` in the new submenu **Plugins > VRKnob > VR controllers** (with "Log where they point").
  - **Settings** (VR tab): `xr_pointers` = controller targeting (default on); `xr_cross` = cross at the laser tip (new, default **off**: X-Plane draws its own laser dot); `axis_left_turn`, `axis_left_turn2`, `axis_right_turn`, `axis_right_turn2` = `{index, invert}` (`HandAxis`), deadzone/rate/expo from `axis_turn` / `axis_turn2`.
  - **Info window:** shows the source that got the last input (else a locked one, else the gaze focus, else a hand's), e.g. `right controller: LOCKED 1.2 s`. `vrknob/edit` edits the last-used source's control.
  - **Log:** hand lines carry the prefix `left ` / `right ` (`right FOCUS #109 …`, `right LOCK …`, `right ACT cw …`, `left AXIS turn …`); hand FOCUS lines only for controls, not gaps.
  - **Tests:** controller lock kind (`test_lock.cpp`); settings rows/round trip cover the new keys. The per-source glue is X-Plane-only (no hand poses in sim-test scripts).
  - **Test (user, Windows, VR, C172):**
    1. Copy `dist/VRKnob/`. In X-Plane's joystick settings bind, e.g., right Touch A/B → `vrknob/right/cw` / `vrknob/right/ccw` (or learn the right thumbstick: **Plugins > VRKnob > VR controllers > Learn right thumbstick axis for cw/ccw**, after setting that axis to "none" in X-Plane), and a button → `vrknob/right/push`. The same for the left hand if you like.
    2. Point the right laser at the heading bug: it lights up (focus colour). Turn: it locks (stronger colour), the heading changes, the info window says `right controller: LOCKED …`. Move the laser away while turning: it stays on the heading bug until the timeout.
    3. Meanwhile look at the OBS knob and turn the joystick encoder (`vrknob/cw`): the gaze locks OBS while the hand keeps the heading bug.
    4. Both hands on different knobs at the same time; a push button with `vrknob/right/push`.
    5. X-Plane's own laser clicks / twist still work; gaze targeting off (`vrknob/toggle`) leaves the hands working.
    6. Send `Log.txt`; say whether the hand highlights while sweeping the laser are helpful or distracting (they decide the defaults before merging).
- **2026-11-28:** **Step 2 verified** (user, VR, C172; `xp12_files/Log.txt`): gaze and controllers work at the same time; right thumbstick learned as an axis for cw/cw2 (axis 127, ~1,900 axis steps); buttons bound to `vrknob/right/push…` work; the only ignored inputs were "points at no control". The learn warning "not centred (rested at 0.09 / 0.27)" was harmless: the axis drove both directions.
- **2026-11-28:** **Step 2b** (user requests; 120 tests pass, `./build.sh all` clean; sim test pending).
  - Cross colours per source: `cross_color` (gaze, green as before, was hard-coded), `xr_left_color`, `xr_right_color` (light blue); palette cells 3/4; files `cross_left.obj`, `cross_right.obj`.
  - Highlight per source: `highlight` (gaze), `xr_left_highlight`, `xr_right_highlight` (default **off**).
  - Laser per controller: `xr_left_laser`, `xr_right_laser` (default off), in the hand's colour; `LaserSizes` (105 lengths 0.05–3 m, 4 % steps, rounded down so it ends at the surface), `laser_left/right.obj`, placed at the controller along the ray every frame.
  - Hand axes are full `AxisSettings` (deadzone, rate, expo; same defaults as the joystick axes). Your `axis_right_turn: {index: 127}` stays valid.
  - Settings window: new tabs **Left hand** / **Right hand** (highlight, colour, laser, both axes); 8 tabs.
  - **Fix:** controller rays ignored scene geometry within `occlusion_near_m` (0.35 m) of the hand: that zone is for the pilot's seat/armrest, but the hand is often 0.25–0.4 m from the panel (Step 1 marks), so the laser could see through the panel. Hand resolvers now use `RayOrigin::Controller` (no near zone; unit test).
  - **Test (user):** Settings > Left/Right hand: laser on → a light-blue beam from the controller to the panel (ends at the surface, follows smoothly); change the colours; crosses on (Settings > VR) → light blue; highlight on/off per hand and for the gaze (Display tab).
- **2026-11-28:** **Step 3: controller buttons through the layer, vibration, touch mode** (user decisions: hold grip = VRKnob, auto mode dropped, grip may be taken from X-Plane; vibration on lock and per step, switchable; touch mode as an alternative; probe and interception in one round). 126 tests pass, `./build.sh all` clean; sim test pending.
  - **Layer (bridge v2):** own actions on the Touch profile (B/Y, A/X, stick click, trigger, grip, thumbstick, haptic; if the runtime rejects them, aim only). After each sync: raw inputs → `HandClaims` (press/deflection started with the grip held = VRKnob's until it ends; grip hidden while the hand is enabled). X-Plane's actions/bindings are recorded; `xrGetActionState*` hooks report released/zero for claimed inputs (both-hands queries: the other hand's state), `changedSinceLastSync` kept consistent. `vrknob_xr_configure()` (nothing hidden until the plugin configures), `vrknob_xr_haptic()` (applied at the next sync).
  - **Probe lines** in `VRKnob_xr.log`: app extensions, every `app action` (type, subaction paths), every Touch `app binding`, `probe: app reads X for left/right/both hands`, current profiles + which app actions read claimable inputs, each claim (`right lower (A/X): VRKnob's` / `back to the app`), actions that mix claimed and unclaimed inputs, a next chain on `xrSyncActions` (priority extension).
  - **Plugin:** per hand `xr_<hand>_buttons` (default on) and mapping `xr_left_y/x`, `xr_right_b/a`, `_stick_click`, `_trigger` (none/push/pull/push_left/push_right; defaults 1, 2, 3, 4) and `_stick_lr` / `_stick_ud` (none/turn/turn2; defaults turn, turn2, right/up = cw). Claimed presses → `handle_button()` of that hand (in order, short taps between frames included); the claimed stick drives the hand's `AxisStepper` with its axis settings (a learned joystick axis still works when the stick isn't claimed). Button 4 = trigger with the grip held (instead of a double click, which would delay button 1/2).
  - **Vibration:** `xr_haptic_lock` (40 ms), `xr_haptic_ticks` (10 ms per executed step and button press), `xr_haptic_strength` 0.5.
  - **Touch mode:** `xr_targeting` = laser / touch, `xr_touch_reach_m` 0.02: `TargetResolver::touch()` picks the control whose bounds the controller tip touches (nearest, hysteresis 1.5 × reach; part = nearest part). Unit test.
  - **Tests:** fake runtime extended (state queries from physical inputs, profiles, events, haptics): a full grip/press/stick/trigger/haptic/disable scenario; pure tests for path parsing, claims, masks, change tracking.
  - **Test (user, VR, C172):**
    1. Copy `dist/VRKnob/`. In X-Plane's joystick settings remove the earlier VR-controller bindings to `vrknob/right/*` (or keep them: they work without the grip; the learned axis 127 too).
    2. Without grip: X-Plane's controllers as usual (click, teleport/turn, menu).
    3. Point the right laser at the heading bug, hold the grip, push the stick right/left: the bug turns, the controller ticks per step, a lock buzz. X-Plane must not teleport/turn. Up/down on a concentric knob (GPS): inner knob. B: push, A: pull, stick click: button 3, trigger: button 4 (e.g. a switch).
    4. Press A without grip, then grab the grip while holding A: X-Plane keeps the A press (no stuck buttons).
    5. Settings > VR: vibration off/on; targeting mode touch: touch the heading knob with the controller tip and turn.
    6. Send `Log.txt` and `<plugin>/openxr/VRKnob_xr.log`. If something leaks to X-Plane (it teleports while you turn), the probe lines show which X-Plane action did it.
- **2026-11-29:** **Step 3 verified** (user, VR, C172; `xp12_files/Log.txt`, `VRKnob_xr.log`): "it just works". Without the grip X-Plane behaves normally; with the grip held all VRKnob inputs work and nothing reaches X-Plane. **Probe findings:** X-Plane creates one action per physical input path (`_user_hand_right_input_b_click`, `…_thumbstick`, `…_squeeze_value`, also `trackpad`, `menu`, `squeeze_force/click`, `pinch_ext` for other controllers), without subaction paths, and queries them "for both hands"; each action has one binding, so masking is 1:1 (the OtherHand case never occurs). X-Plane enables `XR_EXT_eye_gaze_interaction` and `XR_EXT_hand_tracking` itself (relevant for M3). VDXR rejects the HP, Varjo and hand-interaction profiles (for X-Plane too). **Decision (user):** interception is the way VR controllers are used.
- **2026-11-29:** **Step 3b** (user requests; 128 tests pass, `./build.sh all` clean; sim test pending).
  - Hand axes: the joystick-axis part is gone (no `index`, no learn commands, no "Learn … thumbstick" menu items); the Left/Right hand tabs keep invert, deadzone, max steps/s and expo for the layer's thumbstick (cw/ccw and cw2/ccw2). An old `"index"` in settings.json is ignored.
  - Controller lock: own timeout `xr_lock_timeout_s` (1.5 s); `xr_unlock_on_grip_release` (default on): while the grip is held the lock doesn't time out, releasing it ends the lock at once, after any press / stick deflection that started under the grip ended (`LockStateMachine::hold_open`, unit test).
  - `xr_laser` (one setting for both hands, default off) replaces `xr_left_laser` / `xr_right_laser`; `xr_show_on_grip` (default on): crosses and lasers only while that hand's grip is held.
  - **Test (user):** hold the grip on the heading bug and turn, let go: `right UNLOCK (grip released)` at once, the next grip+turn on another knob locks that one; switch "Unlock on grip release" off: the lock lasts the controller timeout. Lasers/crosses on: visible only while the grip is held; "only while grip held" off: always.
---

## 1. Goal
In VR, using cockpit knobs with controllers or a mouse is fiddly. The plugin:
1. works out which cockpit control (knob, button, lever) the pilot is looking at, from the head-centre ray or, later, eye tracking;
2. works out what that control changes (dataref or command);
3. sends input from a physical device to that control. Today that's the encoders and buttons on the user's existing joysticks, which X-Plane sees as button presses and which are bound to the plugin's commands;
4. **locks** onto that control on the first encoder tick or button press, and keeps it locked while input keeps coming. The lock lasts until a configurable timeout passes with no input, wherever the pilot looks in the meantime.

## 2. Feasibility
### X-Plane 12: feasible, by parsing the aircraft files
The SDK has no "which manipulator is under this ray" API, no manipulator list, no hover callbacks and no eye-tracking API. But aircraft are open text files:
- The `.acf` lists the attached objects (`P _obja/N/...`).
- The cockpit `.obj` files (OBJ8) hold every clickable area: triangles, the animation transforms (each driven by a dataref or `CMND=`), and an `ATTR_manip_*` line naming the **exact dataref or command**.

So the plugin parses the cockpit OBJ, rebuilds the clickable geometry from live datarefs, and casts its own gaze ray against it. Risk: payware with encrypted or runtime-built geometry will need manual profiles.

### MSFS 2024: on hold
Only partly feasible: SimConnect plus WASM; marketplace models are encrypted, so a "teach mode" would map gaze direction to input events instead. The design stays as it was (see git history of this file); no work until the X-Plane plugin is usable. Placeholder: `msfs/README.md`.

### Eye tracking (later)
Neither sim gives plugins eye gaze. An OpenXR API layer would read `XR_EXT_eye_gaze_interaction` and publish gaze relative to the head through shared memory; the plugin applies it to its own head pose. Gaze accuracy is about 1–2°, so target selection snaps within an angular cone.

## 3. Findings from the SDK docs (`XPSDK430/XPlane-Plugin-SDK.md`)
1. **SDK level:** define `XPLM200, 210, 300, 301, 302, 303, 400` only (every level up to 4.0 must be listed; 302 enables `xplm_Phase_Modern3D`). Nothing we need is newer, and the plugin then loads on any X-Plane 12. (The bundled SDK is 4.3; X-Plane 12.4.0 wrongly reports its SDK as 421.)
2. **Commands in animations:** `ANIM_* … CMND=sim/...` animates on a command's pressed state, and datarefs may carry an index (`name[3]`). The parser and evaluator handle both. Command state is tracked with pass-through command handlers.
3. **Late datarefs:** xlua/SASL datarefs appear late. Enable `XPLM_WANTS_DATAREF_NOTIFICATIONS` and re-resolve on `XPLM_MSG_DATAREFS_ADDED`. Use `XPLMCanWriteDataRef`/`XPLMGetDataRefTypes` to choose the setter and to flag read-only targets.
4. **Init and threading:**
   - No XPLM calls in global initialisers.
   - Aircraft work runs in the first flight loop and on `PLANE_LOADED`/`PLANE_UNLOADED`/`LIVERY_LOADED`.
   - Datarefs may only be touched on the main thread; parsing (pure core code) may run on a worker thread.
5. **Head-pose sources** compared in Spike A (result: `pilots_head_*` follows the HMD and is CG-relative; see the status log):
   - `sim/graphics/view/pilots_head_*`;
   - `XPLMReadCameraPosition`;
   - `modelview_matrix` inside a 3D draw callback, with `draw_call_type` 3/4 meaning the left/right eye in VR. Draw callbacks are costly, so this one is for the spike or as a fallback only.
6. **VR window:** use `XPLMCreateWindowEx`, switch to `xplm_WindowVR` on `XPLM_MSG_ENTERED_VR` and back on `EXITING_VR`.
7. **Marker:** create the `XPLMInstance` from a flight loop, never from a draw callback; create/destroy **pre**-flightloop (`BeforeFlightModel`), otherwise X-Plane logs an `E/PLG` warning. Its custom datarefs must be registered before `XPLMLoadObject`. Use `XPLMInstanceSetPositionDouble`.
8. **Packaging:**
   - Layout: `VRKnob/{win_x64,lin_x64,mac_x64}/VRKnob.xpl`.
   - Windows uses the dynamic CRT (`/MD`), as Laminar recommends; a static CRT uses up TLS slots.
   - Linux uses hidden visibility and a version script that exports only `XPlugin*`.
9. **Automated in-sim tests:** `X-Plane.exe --script=<file>` runs `acf`, `command`, `dref set`, `expect`, `wait` and `quit`, and logs pass/fail to Log.txt.

## 4. Findings from the Laminar C172 (`xp12_files/Cessna 172 SP/`)
1. **Where the manipulators are:** all 159 `ATTR_manip` lines (= 154 definitions plus 5 modifier lines) are in `Cessna_172SP_cockpit.obj` (5,485 vertices, about 6.5k triangles, 157 TRIS batches).
   - The ACF lists that file as `_obja/0`, with a path relative to `objects/` (`../Cessna_172SP_cockpit.obj`). The 27 instrument OBJs have no manipulators.
   - The loader still scans every `_obja` entry.
   - Honour `_obj_hide_dataref`; ignore `_v10_is_internal`, which holds garbage values.
2. **Size:** brute-force ray tests are cheap, so **no BVH in the MVP**.
3. **Manipulator mix:**

   | Type | Count |
   | --- | --- |
   | `command` | 87 |
   | `command_knob` | 20 (heading bug, OBS, baro, DG, ADF, VS, G430, fuel selector, magnetos) |
   | `command_switch_up_down` / `left_right` | 16 |
   | `axis_knob` | 13 |
   | `toggle` | 3 |
   | `noop` | 7 (occluders: block the ray, do nothing) |
   | `none` | 3 (ends the previous manipulator; not clickable, not an occluder) |
   | `drag_axis` | 4 |
   | `drag_rotate` | 1 |
   | `drag_xy` | 2 |
   | `wrap` | 1 |
   | `wheel` | 1 (modifier of the previous manipulator) |
   | `keyframe` | 1 (modifier of the previous manipulator) |

   The MVP covers 139 of the 159.
4. **Line grammar:** `ATTR_manip_<type> <cursor> <params…> <dataref|cmd…> <tooltip…>`. Fields are separated by tabs or spaces. The tooltip becomes the overlay label, with the command name as the fallback.
5. **Animation:** `ANIM_rotate/trans`, `*_key` tables, `ANIM_hide`, `CMND=`, detents and `ATTR_manip_keyframe` are all present (most of it is M2).
6. **xlua:** `laminar/c172/*` datarefs and commands are created by xlua, so they need late resolution (§3.3).
7. **`*_vrconfig.txt`:** `BEGIN_MANIP … DEG_PER_ACTION / HOLD_MANIP`. `HOLD_MANIP` means the push must be held (the ignition, to crank). Parse these as optional hints in M2.
8. **Coordinate frames:** ACF `_pe_xyz` is in feet **in the same frame as the cockpit OBJ** (confirmed in Step 3: −0.244, 0.460, 1.067 m sits in the front-seat volume). vrconfig `PRESET_XYZ` uses another origin (its z is 0.07). The CG keys are in feet. Attached-object offsets (`_v10_att_*_acf_prt_ref`) are all zero for the C172; their units are unverified (probably feet). Spike A confirms how `pilots_head_*` relates to this frame.
9. **Parser robustness:** real files contain malformed numbers (`-2.5.000000`, read like atof) and value-less static `ANIM_trans`/`ANIM_rotate`. [verify] Keyframe interpolation clamps at the table ends; whether X-Plane extrapolates instead affects only out-of-range values.

## 5. Architecture
```
 joystick encoders/buttons ─► X-Plane joystick bindings ─► vrknob/* commands
                                                               │
 ┌──────────────── core (C++20, sim-independent, no XPLM) ─────▼────────┐
 │ GazeSource ─► TargetResolver ─► LockStateMachine ─► Actuator (abstract)│
 │ (head/eye ray)  (manipulators +  (IDLE/LOCKED,                         │
 │                  angle cone,      timeout)                             │
 │                  hysteresis)                                           │
 └───────────────────────────────────────────────────────────────────────┘
      ▲ xplane/ adapter (XPLM plugin)       (msfs/ adapter: on hold)
      ▲ later: OpenXR eye-gaze layer → shared memory
```
- **2026-11-29:** **Name stays VRKnob** (user): the core is still efficient, ergonomic turning of knobs in VR; controllers and eye tracking are new ways to do that. A tagline can show the scope. Licence for the public release still open (options discussed: MIT + donations, PolyForm Noncommercial, closed freeware).
- **2026-11-29:** **Licence: MIT stays, donationware** (user). README: name note (forks shouldn't be published as "VRKnob"); OpenXR headers listed under third-party software. To do: donation link (README "Support" section, `.github/FUNDING.yml`, x-plane.org listing) once the user gives the service and link.
- **2026-11-29:** **Step 3b tested, feedback built** (user; 129 tests pass, `./build.sh all` clean; sim test pending). Grip lock is a choice `xr_grip_lock` = off / hold (default: no timeout while held, release unlocks) / release (normal timeout, release unlocks). Thumbstick settings per physical direction: `xr_<hand>_stick_lr` / `_ud` = `{drives: none|turn|turn2, invert, deadzone, max_rate_hz, expo}` ("Stick left/right", "Stick up/down"); mapping helpers in core (`xr_mapping.h`, unit-tested). Defaults: `xr_laser` on (with `xr_show_on_grip`: while the grip is held), crosses off, `info_window` off. Removed: `vrknob/left|right/*` commands, `vrknob/xr_mark`, menu items for encoder trace / mark / axis learning / VR controllers submenu / head probe (their commands stay for development). `xr_verbose_log` (default off): hand FOCUS lines, the layer's action/binding/claim lines (layer part via `VRKNOB_XR_VERBOSE`, next X-Plane start). Existing settings.json files keep their old values; new defaults only for missing keys.
- **Lock state machine:**
  - `IDLE`: highlight the current candidate.
  - First tick or press: lock and pass the input through.
  - `LOCKED`: every input goes to the target and resets the timer; gaze is ignored.
  - Timeout (default 1.5 s) → `IDLE`.
  - Options: long-press to release, double-press to pin, a separate timeout for buttons.
- **Target resolution:**
  - Build the gaze ray in aircraft/OBJ coordinates.
  - Score by angular distance: 0 for a triangle hit, otherwise the angle to the bounding sphere.
  - Reject anything occluded or outside the cone (default 3°).
  - Add hysteresis; use a 1€ filter for eye samples.
- **Actuator mapping (MVP):**
  - `command_knob(2)`: cw/ccw → up/down commands.
  - `command_switch_*`: cw/ccw → the two commands.
  - `axis_knob`: step by the click delta, clamped.
  - `toggle`: flip the value.
  - `command`: push → `CommandBegin` while held, `CommandEnd` on release.
- **Feedback:** a VR window showing the label, value and lock countdown. Later: an `XPLMInstance` marker and a click sound.

## 6. Build environment
- **Generator and presets:** CMake ≥ 3.28 + Ninja + `CMakePresets.json`. Workflows: `dev` (Linux debug + tests), `linux-release`, `windows-release`. `./build.sh all` runs all three.
- **Compilers:** clang/LLVM 20.
  - Linux: `clang++-20`, C++20, static libstdc++.
  - Windows: `clang-cl-20` + `lld-link-20` against the MSVC CRT and Windows SDK from **xwin** (`~/.xwin`). Uses `/MD` and `/Z7` and writes a PDB. Toolchain file: `cmake/toolchain-clangcl-xwin.cmake`.
- **Install:** on the system, not Docker (decided 2026-11-14). A Dockerfile can come later for CI. A GitHub Actions matrix can add `mac_x64` later.
- **Dependencies:** FetchContent with pinned versions: doctest v2.4.12. nlohmann/json comes later, for profiles.

## 7. Repository layout
```
fs_vr_controls/
├── README.md (users / GitHub), THIRD_PARTY_NOTICES.txt, CLAUDE.md, project_plan.md
├── build.sh, CMakeLists.txt (version), CMakePresets.json
├── cmake/        toolchain-clangcl-xwin.cmake, XPlaneSDK.cmake (XPLM::SDK), CompilerWarnings.cmake, git_info.cmake
├── profiles/     README.md (format, editors); community/ shipped profiles + contribution guide
├── core/         sim-independent library (vrknob::core): NO XPLM includes
├── xplane/       the plugin (only place with XPLM includes), exports.map
├── tools/        obj8dump: dump an aircraft's manipulators
├── tests/        doctest unit tests (+ fixtures/)
├── sim-tests/    X-Plane --script smoke tests (Step 4)
├── msfs/         on-hold placeholder
├── XPSDK430/     SDK + SDK docs (gitignored)
├── xp12_files/   files from X-Plane tests: Log.txt, C172 (gitignored)
└── dist/         VRKnob/ staged fat plugin; VRKnob-<version>.zip release (gitignored)
```

## 8. Steps in detail
### Step 1: Toolchain + scaffold ✅
Presets, toolchain, SDK module, core lib with version, doctest, and a minimal plugin. The plugin enables features, logs its version, does its init after the sim is running, and logs plane-loaded and VR messages. Verified in the sim on 2026-11-14.

### Step 2: Spike A, head pose in VR ✅
**Result:** gaze = `pilots_head_*` + CG offset (OBJ frame); aiming error ≤ 1.1°, no bias (status log, third test). Protocol below kept for re-checking other aircraft.

**What the probe does** (`xplane/src/headprobe.*`):
- **Controls:** commands `vrknob/headprobe/toggle | mark | reset`, also under `Plugins > VRKnob`.
- **While active:**
  - A window shows live values and the next target. It moves into VR automatically and is hidden otherwise.
  - On the desktop, a green `+` marks the screen centre.
  - A 5 Hz `VRKnob: HP …` log line records:
    - `pilots_head_*`;
    - `XPLMReadCameraPosition`;
    - aircraft `local_xyz` and attitude;
    - per-eye modelview poses (`mv1` mono, `mv3`/`mv4` left/right eye) from a Modern3D draw callback, which is registered only while the probe runs.
- **Pose sources** are converted into the aircraft frame (world → aircraft via local_xyz + psi/theta/phi).
- **Each MARK** logs the angle between every source's ray and the target's centroid from the parsed OBJ, under two origin hypotheses:
  - `obj`: the source is already in the OBJ frame;
  - `cg`: it is relative to the CG, offset (0, cgY, cgZ) ft.

  Marks also log the raw modelview matrices and every VR/head dataref found by introspection (`HP DREF` list on start).
- The live window shows the same errors for the next target. When you look straight at a target, the right source/hypothesis drops to about 0°.
- Overlays (reticle, highlight) are XPLMInstance objects whose OBJ/PNG files are generated at runtime. OpenGL drawing from Modern3D produced nothing in X-Plane 12 Vulkan; the callback is kept only as a diagnostic counter.

**Visual aids** (while the probe is active; XPLMInstance objects generated into `dist/VRKnob/generated/` at runtime):
- a **green cross** fixed at the centre of the headset (or screen) view;
- the **next target highlighted**, pulsing, in **yellow** (hypothesis "OBJ = aircraft frame") and **magenta** (hypothesis "OBJ relative to CG"). Normally only one sits on the real control.

**User protocol** (C172; cold and dark is fine):
1. Bind `vrknob/headprobe/mark` (and optionally `toggle`) to a joystick button. The menu works too, but a button is easier in VR.
2. **VR:**
   - Start the probe.
   - **Note which colour (yellow/magenta) sits on the heading bug knob**, and whether the cross looks single, not doubled.
   - Put the green cross on the highlighted control and press mark; the highlight moves to the next target. Targets: ① heading bug knob, ② OBS1 knob, ③ baro knob, ④ battery switch, ⑤ fuel selector (floor, between the seats).
   - Do the round **twice**: marks 1–10.
3. **Desktop 3D cockpit:** leave VR and press `reset`. Put the green cross on each highlighted target with mouse-look and mark it. One round: marks 11–15.
4. Stop the probe, copy `Log.txt` into `xp12_files/`, and report the colour observation.

**Outcome:** which source follows the HMD; the `obj` or `cg` hypothesis (or the residual offset to fit); and the typical aiming error, which sizes the snap cone.

### Step 3: Spike B, OBJ8/ACF parser ✅ (host)
- `core/acf`: the `_obja` list (file, `_v10_att_*` offset/rotation, `_obj_flags`, `_obj_hide_dataref`), `_pe_xyz`, CG. Paths may contain both `\` and `/`.
- `core/obj8`:
  - VT/IDX/TRIS;
  - the ANIM stack (rotate/trans/hide/show, `*_key`, `CMND=`, `[idx]`);
  - the full `ATTR_manip_*` grammar, including tooltips.
- `tools/obj8dump`: prints manipulators with type, bindings, label, triangle count and centroid/bounding sphere.
- Acceptance (met): on the C172, 154 manipulators (159 lines) with the type counts in §4.3, and the heading bug bound to `sim/autopilot/heading_up/down`.
- Tests: `tests/fixtures/mini.{obj,acf}`, plus `tests/test_c172.cpp`, which is skipped when `xp12_files/` is absent.
- In-sim check (pending): the plugin parses the aircraft on load and logs `aircraft parsed in … ms: N/N objects, M manipulators`.
- Moved to Step 4: the synthetic gaze test (ray from the pilot eye to each MVP manipulator's centroid must pick it), because it needs the TargetResolver.

### Step 4: Milestone 1 MVP (C172) ✅
Split so that **target selection is tested in the sim before anything is actuated**. All tunables live in one `Settings` struct (`core/settings.h`) now; a settings file and UI follow in M5.

**4a: core (host only, unit tests)** ✅
- `Settings`:
  - `enabled`;
  - `mode` = always | push-to-lock;
  - lock timeout 1.5 s;
  - fallback cone 2°;
  - hysteresis;
  - `concentric_primary` = outer (default) | inner | gazed;
  - highlight on/off, focus colour light blue 50 %, locked colour light blue 80 %;
  - cross surface offset, default distance.
- **Controls:** group co-located manipulators (centres closer than about half the smaller radius) into one control with parts. Each rotary part gets a role: primary/secondary (outer/inner by radius, according to `concentric_primary`), plus push.
- **Ray casting:** Möller–Trumbore on a BVH.
  - **Hotspots:** the posed manipulator triangles, including `ATTR_draw_disable` ones.
  - **Scene:** visible, non-animated triangles of all objects within about 2.5 m of the pilot eye. Glass objects are excluded. Object-level hide datarefs and ANIM hide/show are evaluated once with a `ValueFn`.
- **TargetResolver:**
  - the gaze ray (`pilots_head_*` + CG offset) picks the front-most hotspot hit, as X-Plane does for mouse clicks, unless the scene is closer, which means the control is occluded;
  - otherwise the best control by angle within the cone, if it isn't occluded;
  - hysteresis on the cone fallback;
  - it returns the control, the part hit, and the hit point for the cross (nearest of the scene or hotspot hit).
- **Tests:**
  - the synthetic gaze test (pilot eye → each C172 control);
  - the 15 recorded probe marks must resolve to their targets;
  - grouping of concentric knobs and push knobs;
  - BVH equals brute force.

**4b: show the focus, no actuation (first in-sim test)** ✅
- Plugin `Controller`:
  - gaze from `pilots_head_*` in the flight loop;
  - `vrknob/toggle` (menu item with checkmark);
  - `vrknob/hold` for push-to-lock.
- Overlays (instances):
  - **focus highlight** (light blue 50 %, shells generated once per aircraft load);
  - **green cross on the gaze hit point**, about 1 cm in front of the surface, facing the viewer, constant angular size, default 0.7 m when nothing is hit. It's shown whenever targeting is active.
- Log focus changes (`VRKnob: FOCUS …`) and ray-cast timing.
- **User test protocol (C172, VR first, then desktop):**
  1. Copy the new `dist/VRKnob/` (the old `generated/` folder can go). Optionally bind `vrknob/toggle`, `vrknob/hold` and `vrknob/mode_toggle` to buttons.
  2. Load the C172. Targeting is **on** by default (`Plugins > VRKnob > Gaze targeting on` is checked). Expected:
     - a **green cross** where you look, sitting on the panel surfaces;
     - a **light-blue highlight** on the control under the cross.
  3. Slowly sweep across a dense area: G430 buttons and knobs, audio panel, switch row, and the heading/OBS/baro knobs. Note any wrong picks, flicker, or a cross that floats or sinks into the panel.
  4. Toggle targeting off and on (cross and highlight disappear and reappear).
  5. Switch to push-to-lock mode: nothing shows until you hold `vrknob/hold`; releasing logs `HOLD released: would lock …`.
  6. Repeat a short sweep on the desktop (mouse-look), then put `Log.txt` into `xp12_files/` with your notes.

**4c: lock + actuation** ✅
- LockStateMachine (injected clock) + tests:
  - IDLE → LOCKED on the first input (or on hold release in push-to-lock mode);
  - each input resets the timeout;
  - LOCKED shows the stronger blue.
- Commands:
  - `vrknob/cw|ccw|push` act on the primary part;
  - `vrknob/cw2|ccw2|push2` act on the secondary part.
- Actuator (MVP mapping, §5).
- **User test protocol (C172; VR, then desktop):**
  1. Copy the new `dist/VRKnob/`. Bind an encoder to `vrknob/cw` / `vrknob/ccw` and a button to `vrknob/push`; optionally a second encoder to `vrknob/cw2` / `vrknob/ccw2`, plus `vrknob/hold`.
  2. Always-on mode:
     - Look at the heading bug and turn: the highlight turns stronger blue and the bug moves.
     - Look away while turning: it stays locked. Stop for 1.5 s: it unlocks (lighter blue on the new focus).
  3. Try:
     - OBS1;
     - baro (turn + push = 29.92);
     - the G430 (outer knob on cw/ccw, inner on cw2/ccw2, push = cursor);
     - COM volume (turn + push squelch);
     - a switch (cw = on/up, ccw = off/down);
     - an audio-panel button (push);
     - the fuel selector, throttle/mixture (5 % steps) and elevator trim.
  4. Push-to-lock mode: hold `vrknob/hold`, look at a knob, release, then turn while looking elsewhere.
  5. Note anything that turns the wrong way, does nothing, or locks the wrong control; then send `Log.txt`.

**4d: feedback + regression** ✅
- VR info window (label, value, lock countdown).
- `sim-tests/c172_smoke.txt`.
- **User test protocol:**
  1. Copy the new `dist/VRKnob/`, including `sim-tests/`.
  2. **VR:**
     - The "VRKnob" window appears when you look at a control: label, bindings, values.
     - Turn a knob: it shows `LOCKED` with a countdown.
     - Check that it's readable, and grab/move it if it's in the way.
  3. **Desktop:** the same window floats on the 2D screen.
  4. **Smoke test** (desktop, from the X-Plane folder):

     ```
     X-Plane.exe --script="Resources/plugins/VRKnob/sim-tests/c172_smoke.txt"
     ```

     X-Plane loads the C172, runs the checks and quits. Then send `Log.txt` and any `*.png` failure screenshots from the X-Plane folder.

### Later milestones
- **M2, X-Plane complete** (order approved 2026-11-14):
  - **M2a: settings file + per-aircraft profiles** ✅. Delivered: ignore, invert, step/step2 and the per-input bindings below, plus `settings.json`, templates and `vrknob/reload`. Test protocol:
    1. Copy the new `dist/VRKnob/` (it now contains `profiles/` and, after the first start, `settings.json`).
    2. Load the C172. The log shows `profile Cessna_172SP.json: loaded` and `profile: 16 entries, 16 controls configured, 1 ignored`, with no `does not exist` lines.
    3. Check:
       - OBS1/OBS2, DG drift and the ADF card turn the right way with `cw`;
       - push flips the rocker switches (battery, beacon, landing light, …) on and off;
       - the info window shows `[inverted]` / `[profile: flip …]`.
    4. Edit `profiles/Cessna_172SP.json` (e.g. remove `"invert": true` from OBS1), use **Plugins > VRKnob > Reload settings and profile**, and check that OBS1 turns the other way again.
    5. Look at `profiles/templates/Cessna_172SP.json` (all controls). Optionally change `settings.json`, e.g. `"lock_timeout_s": 3`, and reload.
  - **M2b: encoder handling** ✅ (TCA filter tested in the sim): auto-repeat while held, smoothing, acceleration (global defaults + per-control). Test protocol:
    1. Copy the new `dist/VRKnob/` (back up your profile edits first). `settings.defaults.json` appears and lists the new keys.
    2. **Heading bug:** turn slowly (one step per click), then spin fast: the bug moves up to 4× per click, and the log shows `ACT cw x… `.
    3. **COM volume or throttle** (value controls): same, the steps grow when spinning fast.
    4. **Auto-repeat:** bind a plain (non-encoder) button to `vrknob/cw`, hold it on the heading bug: after 0.4 s it repeats about 10 steps per second.
    5. **Reverse jitter:** if your encoders sometimes "tick back", the log shows `dropped` lines and the knob doesn't jump back.
    6. **Tuning:** try `"accel_max": 1` (no acceleration) or other values in `settings.json`, reload; optionally a per-control override in the profile, e.g. `"accel_max": 8` on the heading bug.
    7. Rerun `sim-tests/c172_smoke.txt` (its clicks are 0.3 s apart, so no acceleration) and send `Log.txt`.
  - **M2c: moving parts** ✅: live re-posing of animated manipulators/highlights (levers, covers, `CMND=`).
  - **M2d: remaining types** ✅: detents, `drag_xy`, vrconfig hints.
  - **M2e: Zibo mod 737-800 stress test** (+ smoke test) ✅ done (`zibo_smoke.txt` 15/15, 2026-11-15).
  - **per-aircraft JSON profiles** (user requests 2026-11-14). Controls are identified robustly (object file + manipulator bindings/label, not indices). Global defaults live in `vrknob::Settings`; a profile overrides them per control:
    - **responsive / ignored:** choose which controls react to gaze, to further reduce wrong picks among close controls;
    - **per-input behaviour** for `cw`, `ccw`, `cw2`, `ccw2`, `push` and `push2`. Each input can be:
      - the default (from the manipulator);
      - a command (once, or begin/end);
      - a dataref step or set;
      - nothing.

      This also lets a push on a rocker switch toggle it, or lets `cw2` drive another function;
    - **invert turn direction** (swap cw/ccw), only for knobs the user reports as wrong (the C172 OBS/DG turned out to be correct as they are);
    - **step size per click** (dataref delta, or repeat count for commands);
    - **steps per second while `cw`/`ccw` (`cw2`/`ccw2`) are held**: auto-repeat via the command's continue phase;
    - **encoder input smoothing**: debounce, and dropping stray reverse pulses from jittery encoders;
    - **encoder acceleration**: fast spinning multiplies the step, with a configurable curve. Global default in Settings, per-control override.
- **M3, eye tracking:** OpenXR API layer + 1€ filter. Virtual Desktop's runtime advertises `XR_EXT_eye_gaze_interaction`.
- **M4, MSFS bridge:** on hold.
- **M6 (candidate, evaluated 2026-11-27, not decided): pointing with the VR controllers.** Each hand's laser works like the gaze: it highlights and locks a control, and that hand's thumbstick and buttons drive it like `vrknob/cw|ccw|push|…`.
  - **What's known:**
    - The SDK API has no VR controller functions: no pose, no buttons, no "what the laser points at". `XPLMGetMouseLocation` and the `click_3d_*` datarefs only cover 2D/panel clicks.
    - Everything after the ray is reusable: `TargetResolver::resolve(Ray)`, occlusion, highlights, lock, `EncoderFilter`/`AxisStepper`, `Action` plans.
    - Dataref enumeration is allowed: `XPLMCountDataRefs` / `XPLMGetDataRefsByIndex` / `XPLMGetDataRefInfo` (SDK 4.0, within the XPLM400 limit).
  - **Answered 2026-11-27 (user):** X-Plane has **no controller position datarefs**. The user listed the datarefs in the running sim with a dataref plugin, and https://developer.x-plane.com/datarefs/ has none either. All Touch buttons and axes can be freely reassigned in X-Plane. So Path A is out and Step 0 isn't needed. What remains:
    - Path C now: bind the Touch buttons and thumbsticks to `vrknob/*`;
    - Path B: pointing only via an OpenXR layer, together with M3.
    - ✅ Path C confirmed (user, 2026-11-27): the thumbsticks appear in `sim/joystick/joystick_axis_values` ("Learn axis" works), and X-Plane can also assign `vrknob/*` commands to an axis. README section "VR controllers" added.
  - **Open questions (as evaluated before the answer):**
    - (a) Does X-Plane 12.4 publish controller poses as datarefs? None are known from the docs.
    - (b) Can the Touch buttons and thumbsticks be bound to plugin commands or axes in X-Plane, and which are left free (trigger = click, stick = teleport/turn)?
    - (c) Can X-Plane's own laser be switched off per hand while VRKnob drives it?
  - **Step 0, `vrprobe` (about 0.5 day, plus one sim session):**
    - Enumerate all datarefs; log those whose names match `vr|hand|controller|touch|laser|manip|click`, with type and owner.
    - Record their values while the user moves each controller and presses each button; offline, find which ones follow the controller.
    - The user checks X-Plane's joystick and VR settings for Touch button/axis bindings and tries X-Plane's native knob handling (does the thumbstick or wrist twist turn a knob, and how well?).
  - **Path A, X-Plane publishes the poses (about 3–5 days, plus 2–3 sim test rounds):**
    1. Read the pose per hand → ray in the OBJ frame. Calibrate the frame and the aim-direction offset with aimed marks, as the head probe did.
    2. Refactor `Controller` from one gaze state to N pointers (gaze, left, right), each with its own resolver focus, lock and highlight/cross instances. Overlay variants: one hue per pointer.
    3. Per-hand commands (`vrknob/left/cw…`, `vrknob/right/…`) or per-hand axes through `AxisStepper`, bound to the free Touch inputs.
    4. Settings (pointers on/off, ray source), menu, docs, unit tests (ray from pose, multi-pointer lock), smoke-test script.
  - **Path B, no poses in X-Plane:**
    - Only an OpenXR API layer can see them: a separate DLL registered with the OpenXR loader. It wraps `xrLocateSpace` / `xrSyncActions` and shares poses and inputs with the plugin through shared memory.
    - The same layer is the planned M3 route for eye tracking (`XR_EXT_eye_gaze_interaction`), so the two could share it.
    - Cost: about 2–3 weeks. It needs an installer/registry step and depends on the runtime (VDXR), and the layer runs inside X-Plane's VR session, where a bug breaks VR.
    - Recommended only together with M3.
  - **2026-11-28: Path B started on branch `openxr`** (user: start now, test with controllers, the eye-tracking headset is on its way). Steps:
    1. ✅ **Layer + controller rays** (verified 2026-11-28: crosses exactly at X-Plane's laser): `VRKnob_xr.dll`; enabled by environment variables from `XPluginStart` (no registry); aim poses in VIEW space → `pointer_ray()`; one cross per controller where it points; log `POINT left/right …`; `vrknob/xr_mark` logs both rays for calibration.
    2. ▶ **Per-hand targeting** (built 2026-11-28, sim test pending): the multi-pointer refactor (gaze, left, right), each with its own focus, lock and highlight (one colour per pointer); per-hand inputs (`vrknob/left/*`, `vrknob/right/*`, or the thumbstick axis of that hand); settings; smoke test.
    3. ⬜ **Eye gaze (M3)** when the headset arrives: `XR_EXT_eye_gaze_interaction` (VDXR offers it, see the user's Log.txt) enabled by the layer at `xrCreateInstance`, own binding for `/interaction_profiles/ext/eye_gaze_interaction`, gaze pose in VIEW space; 1€ filter; gaze source setting (head / eyes).
    - **Button interception** (proposal 2026-11-28; **decided and built** the same day as Step 3, see the status log: hold grip only, no auto mode, trigger = button 4 under the grip, touch mode added): VRKnob reads the controller buttons and thumbsticks itself and hides the ones it uses from X-Plane, so no X-Plane joystick bindings are needed and X-Plane keeps everything VRKnob doesn't claim.
      - **How:** X-Plane gets controller input only through OpenXR actions: `xrSyncActions`, then `xrGetActionStateBoolean/Float/Vector2f` per action. The layer (a) reads the raw inputs with its own actions (A/B/X/Y, trigger, grip, thumbstick, stick click), (b) knows which X-Plane action reads which input from X-Plane's `xrSuggestInteractionProfileBindings` (better: `xrEnumerateBoundSourcesForAction`), and (c) hooks `xrGetActionState*` to report "released / centred" for inputs VRKnob claims. The plugin publishes per hand "points at a control" + the claim mapping through a new layer export; the layer decides on press edges by itself (no frame lag), latching each press as a whole (X-Plane never sees half a click).
      - **Modes per hand:** *modifier* (hold a button, default grip: the mapped inputs go to VRKnob while it's held, else to X-Plane) and *auto* (a press goes to VRKnob if the laser is on a VRKnob control when it starts, else to X-Plane). Risk of auto: seated, the laser rests on the panel most of the time, so a press meant for X-Plane (menu, teleport, snap turn) would often be eaten. Auto only for buttons; thumbstick axes only with the modifier.
      - **The modifier itself:** if X-Plane also saw the grip it would grab what the laser points at. So the grip is hidden from X-Plane when it's pressed with the laser on a VRKnob control, else passed through (X-Plane's grab of yoke/levers keeps working when not aimed at a VRKnob control).
      - **Mapping (settings, per hand):** each physical input → none / push / pull / push_left / push_right / turn axis / turn2 axis (thumbstick X/Y with the hand's axis settings) + mode + modifier button. Never the trigger by default (X-Plane's click).
      - **Extra:** haptic tick on lock / per step (`xrApplyHapticFeedback`), only possible through the layer.
      - **Unknowns (probe first):** whether X-Plane queries actions without a subaction path (both hands combined: the layer then has to recombine), whether it uses `XR_EXT_active_action_set_priority` (could suppress our action set), how VDXR reports bound sources.
      - **Steps:** 3a probe (log X-Plane's actions, bindings, `xrGetActionState*` calls and our raw inputs; nothing hidden), 1 sim round; 3b interception with the modifier mode + mapping settings + fake-runtime tests (every state hook, edge latching, "never break the app"); 3c auto mode for buttons; optional haptics. Estimate: about 1 week incl. 2–3 sim rounds.
    - **Other controllers (open, 2026-11-29):** X-Plane itself handles any controller (one action per input path). VRKnob's own input bindings exist only for `oculus/touch_controller` (also what VDXR reports for Quest controllers). Poses, lasers and touch mode already work with every controller profile; buttons need a per-profile table of VRKnob's bindings (Index: a/b, thumbstick, trigger, squeeze; Vive wands: trackpad as stick, trackpad click, menu, squeeze click; WMR: thumbstick + trackpad, menu; HP Reverb G2: like Touch) and role-based settings ("upper/lower button" instead of "B/A"), with the detected controller's button names shown in the settings window. About 1 day + fake-runtime tests; no hardware to test here, users with those controllers would.
    - **Before merging into master:** decide the defaults of `xr_layer` and `xr_pointers` (with `xr_pointers` on, a hand's highlight follows its laser over the panel even for users who never bind `vrknob/left|right/*`); README text without "test version"; release.
  - **Path C, without a ray (fallback):** the Touch thumbsticks/buttons, if bindable, drive the gaze-selected control.
    - That's already possible today by binding them to `vrknob/*`; no new code beyond docs.
- **M5, polish** (plan 2026-11-15 in the status log; M5a ✅, M5b ✅ + control list ▶ built): a settings file + UI for everything in `vrknob::Settings` (enable, mode, timeout, colours, highlight/cross on-off, concentric primary, moving parts occlude, cone, global smoothing/acceleration/repeat defaults, …), a profile editor (perhaps in the VR window: "invert this knob", "ignore this control"), sounds, community profiles, CI, macOS build.

## 9. Verification
- **Host:** `./build.sh all` produces both plugins plus the PDB, and the tests pass. `obj8dump` on the C172 matches §4.
- **Windows (user):**
  - Log.txt load lines.
  - The headprobe log with marks.
  - `X-Plane.exe --script=sim-tests/c172_smoke.txt` passes.
- **Manual MVP scenario (C172):** look at the heading bug and turn → it locks and the heading changes. Look away mid-turn → stays locked. Wait past the timeout, then look at OBS1 and turn → locks onto OBS1. Desktop first, then VR.
