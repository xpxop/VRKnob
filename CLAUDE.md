# VRKnob — "look-and-turn" VR knob plugin for X-Plane 12

Look at a cockpit control in VR, turn a joystick encoder, and the plugin drives that control's dataref or command. It locks onto the control until an input timeout runs out.

**Plan, findings and current status:** see [project_plan.md](project_plan.md). Its "Status at a glance" table and "Status log" are the single source of truth for where the project stands.

## Working rules (from the user)
- **Git:** Claude commits each finished step (built, tests passing, docs updated) on the current branch and pushes to `origin` (https://github.com/xpxop/VRKnob.git; since 2026-11-16). Never force-push or rewrite pushed history; CI settings stay with the user; GitHub releases (annotated tag `vX.Y.Z` + `gh release create` with both zips) only when the user asks.
- **Keep the docs current:** after every finished step, test result, or plan change, update `project_plan.md` (status table, status log, affected sections) and this file if the rules or commands changed. **Tell the user** in the reply which file(s) were updated and what changed.
- **Files from X-Plane:** Log.txt, headprobe logs and aircraft files arrive in `xp12_files/` (gitignored, copyrighted Laminar content). Never copy them into tracked files, except as small trimmed test fixtures.
- **MSFS is on hold.** Work only on X-Plane unless the user says otherwise.
- **`~/xpl_dev`:** the user's older BetterPushback project there should not drive decisions here.

## Test setup
- **Dev:** Linux (Ubuntu 24.04). Claude can't run X-Plane.
- **Test:** the user runs Windows 11 with X-Plane 12.4.3 (Vulkan) at `C:\X-Plane 12`. VR goes through Virtual Desktop (VDXR OpenXR runtime) with Oculus Touch controllers. Input comes from the existing joysticks; their encoders show up as button presses and get bound to `vrknob/*` commands.
- **Install:** copy `dist/VRKnob/` to `C:\X-Plane 12\Resources\plugins\VRKnob\`.
- **Test aircraft:** Laminar Cessna 172 SP (a copy is in `xp12_files/Cessna 172 SP/`). Stress test in M2e: the Zibo mod 737-800 (files will arrive in `xp12_files/`).
- **Runtime files in the plugin folder:**
  - `settings.json`: written with the defaults when missing; `settings.defaults.json`: rewritten on every start with every key and its default;
  - `profiles/<acf stem>.json`: the user's own per-aircraft profile (the editors write it; never shipped, so updates keep it);
  - `profiles/community/<acf stem>.json`: shipped profiles from the repo's `profiles/community/` (C172, Zibo, ToLiss, plus a contribution guide `README.md`), used when there is no own file; the first edit in the sim starts the own file as a copy;
  - **profile identity:** `.acf` names aren't unique, so profiles carry `"aircraft": {studio, author, name}` (from `acf/_studio`, `_author`, `_name`; `Acf::identity`). Only studio + author must match. `choose_profile()` (`core/profile.h`) picks the file: candidates `<stem>.json` and `<stem> (<…>).json`, own before community, matching before legacy (no `aircraft`), others skipped; a new own file for a second aircraft is `<stem> (<studio>).json`. Every profile write goes through `set_profile_aircraft()`. Shipped profiles must have `aircraft` (a test checks them against `xp12_files/`);
  - `profiles/templates/<acf stem>.json`: written on each aircraft load;
  - `diagnostics/<acf stem>_<time>.txt`: written by `vrknob/snapshot` (head pose + all referenced dataref values; `core/snapshot.h`). Ask the user for one when a control misbehaves, and replay it with `obj8dump --snapshot`;
  - `generated/`: overlay objects;
  - `openxr/`: VRKnob's OpenXR API layer `VRKnob_xr.dll` + manifest `XR_APILAYER_VRKNOB_input.json` (Windows); the layer writes `openxr/VRKnob_xr.log`.

## Build & test
```bash
./build.sh all        # dev (Linux debug + unit tests), linux-release, windows-release
./build.sh dev        # Linux debug + ctest only
./build.sh windows    # dist/VRKnob/win_x64/VRKnob.xpl + VRKnob.pdb
./build.sh release    # all, then dist/VRKnob-<version>.zip (users) + dist/VRKnob-<version>-symbols.zip (pdb)
cmake --workflow --preset dev
ctest --preset tests
# dump manipulators (bindings, labels, centroids in the OBJ frame, metres) of an aircraft or OBJ:
./build/linux-debug/tools/obj8dump "xp12_files/Cessna 172 SP/Cessna_172SP.acf" [--summary] [--objects]
# controls as VRKnob groups them / resolve one logged gaze sample (pilots_head_x y z psi the):
./build/linux-debug/tools/obj8dump "xp12_files/Cessna 172 SP/Cessna_172SP.acf" --controls
./build/linux-debug/tools/obj8dump "xp12_files/Cessna 172 SP/Cessna_172SP.acf" --gaze -0.21 0.39 0.07 359.9 -28.5
# profile template / check a profile offline:
./build/linux-debug/tools/obj8dump "xp12_files/Cessna 172 SP/Cessna_172SP.acf" --profile-template
./build/linux-debug/tools/obj8dump "xp12_files/Cessna 172 SP/Cessna_172SP.acf" --controls --profile profiles/community/Cessna_172SP.json
# generated highlight OBJ of control N (as written into generated/ctl/); --controls marks HIDDEN / dynamic(...):
./build/linux-debug/tools/obj8dump "xp12_files/Cessna 172 SP/Cessna_172SP.acf" --highlight 17
# gaze self-test from the pilot eye (pick rate, resolve time) / what the ray to control N hits:
./build/linux-debug/tools/obj8dump "xp12_files/B737-800X/b738.acf" --selftest
./build/linux-debug/tools/obj8dump "xp12_files/B737-800X/b738.acf" --explain 91   # also prints the head pose aimed at it
# control list groups (Area | Side | Name) as computed by core/groups.cpp:
./build/linux-debug/tools/obj8dump "xp12_files/B737-800X/b738_4k.acf" --groups
# reproduce the user's sim state from a diagnostics snapshot (vrknob/snapshot -> <plugin>/diagnostics/*.txt):
./build/linux-debug/tools/obj8dump "xp12_files/ToLissA321_V1p8/a321.acf" --snapshot xp12_files/a321_<time>.txt [--controls|--selftest|--explain N]
```
- **In-sim smoke test** (run by the user on Windows, desktop): `X-Plane.exe --script="Resources/plugins/VRKnob/sim-tests/c172_smoke.txt"` (C172) or `…/zibo_smoke.txt` (Zibo 737, needs the swaps of `profiles/community/b738_4k.json`). Head poses for scripts: `obj8dump <acf> --explain N` prints an "aim pose". See `sim-tests/README.md`. `build.sh` copies `sim-tests/` to `dist/VRKnob/`. Scripts can read the `vrknob/status/*` datarefs.
- **Toolchain:**
  - clang/lld **20** (the MSVC STL from xwin rejects clang < 19), Ninja, CMake 3.28.
  - Windows is cross-built with `clang-cl-20` + `lld-link-20` against `~/.xwin` (xwin 0.10). See `cmake/toolchain-clangcl-xwin.cmake`.
- **Output:** release builds land directly in `dist/VRKnob/{lin_x64,win_x64}/` (and `dist/VRKnob/openxr/` for the layer, Windows only). Debug builds stay in `build/`.
- **Version / release:**
  - The version is `project(VERSION)` in the top `CMakeLists.txt` (bump it there for a release).
  - The plugin shows it with the build's git commit (`cmake/git_info.cmake`, refreshed every build; `-dirty` = uncommitted changes) in the log, the PluginAdmin description and the last `Plugins > VRKnob` menu line.
  - The release zip is staged from an explicit file list in `build.sh`: plugins, `README.md`, `THIRD_PARTY_NOTICES.txt`, `profiles/README.md`, `profiles/community/`, and `LICENSE` if present. It contains no `sim-tests` and no pdb. Release order: commit the version bump, `./build.sh release` (must not say `-dirty`), tag, push, `gh release create`.
- **SDK:** `XPSDK430/SDK` (gitignored); override with `-DXPSDK_ROOT=`. The full SDK docs are in `XPSDK430/XPlane-Plugin-SDK.md`; check them before using an XPLM API.

## Code rules
- `core/` (`vrknob::core`) is sim-independent C++20 and must **never include XPLM headers**, so everything in it stays unit-testable on the host. Only `xplane/` talks to XPLM.
- Define every SDK level up to 4.0 (`XPLM200, 210, 300, 301, 302, 303, 400`; done in `cmake/XPlaneSDK.cmake`). Don't use APIs newer than SDK 4.0 (`XPLM410+`) without discussing it first.
- No XPLM calls in static initialisers. Aircraft-dependent work goes in the deferred first flight loop or the `XPLM_MSG_PLANE_LOADED` handler. XPLM and dataref calls run on the main thread only.
- **X-Plane runs a command at most once per frame:** several `XPLMCommandOnce` calls for the same command in one callback move a knob by one step. Speed comes from firing steps over frames (`EncoderFilter::tick`, one step per frame and channel), never from bursts. Tune encoder filters with recorded traces (`vrknob/encoder_trace`) replayed in unit tests (`tests/fixtures/tca_trace_*.txt`), not by feel.
- Log through `vrknob::xp::log(...)` (`xplane/src/log.h`). Every line is prefixed `VRKnob: ` so it's easy to grep in Log.txt.
- Read datarefs through `vrknob::xp::Dataref` (`xplane/src/dataref.h`). Datarefs that come from aircraft files (`vrknob::DataRef`, possibly with `[idx]`) go through `read_dataref()` / `write_dataref()` in `xplane/src/controller.cpp`, which pick the accessor by type. Commands from aircraft files are executed only via the core `Action` plan (`core/actuator.h`). Input commands: `vrknob/cw|ccw|cw2|ccw2` (turns, through `EncoderFilter`; or a joystick axis via `axis_turn`/`axis_turn2` and `AxisStepper`) and the four buttons `vrknob/push|pull|push_left|push_right` (held like a mouse click, mapped by `button_map()`). Each targeting source (gaze, left and right controller; `Controller::Impl::Source`) has its own focus, lock (`LockKind::Controller` for the hands: always-on, follows `xr_pointers`), encoder filters, pressed buttons, axis steppers and overlays; the hands' commands are `vrknob/left/*`, `vrknob/right/*` and their axes `axis_left_turn(2)` / `axis_right_turn(2)` (full `AxisSettings`). Per source: highlight on/off (`highlight`, `xr_left/right_highlight`), cross colour (`cross_color`, `xr_left/right_color`; palette cells 0, 3, 4) and for the hands a laser (`LaserSizes` length variants, instance at the controller with −z along the ray). Hand resolvers use `RayOrigin::Controller`: no `occlusion_near_m` zone (that one is for the pilot's own seat; a hand is often < 0.35 m from the panel). `near` is a macro in `windows.h`: don't use it as a name in headers. The settings window (`vrknob/settings`), the control editor (`vrknob/edit`, writes the profile entry) and the control list (`vrknob/edit_all`) only draw text and `XPLMDrawTranslucentDarkBox` via `xplane/src/ui_draw.cpp` (no OpenGL) and work in VR as VR windows; their page models, layout and click logic are in core (`settings_ui.h`, `control_editor.h`) and unit-tested. Text fields take keyboard focus with `XPLMTakeKeyboardFocus(window)`. Giving it back (`nullptr`) calls the window's key callback with `losing` **synchronously**, so read any typing state before releasing focus. Ctrl+V pastes via `xplane/src/clipboard.h` (Windows clipboard; no XPLM API). Profile edits from any window go through `Controller::apply_entry()` (live apply + debounced save). Profile files are written only through `upsert_profile_entry()` (ordered JSON, keeps `_` notes), with a one-time `<acf>.json.bak`. Plugin commands use the prefix `vrknob/` and also get an item in the `Plugins > VRKnob` menu (created in `plugin.cpp`; the controller items sit in the submenu **VR controllers**), except the input commands.
- **OpenXR layer** (`xrlayer/`, `VRKnob_xr.dll`; branch `openxr`): VR controller poses (M6), later eye gaze (M3).
  - No XPLM; standalone DLL. It shares only `core/include/vrknob/xr_bridge.h` with the plugin; bump `kXrBridgeVersion` on any layout change.
  - Activation without registry: in `XPluginStart` (setting `xr_layer`) the plugin sets `XR_API_LAYER_PATH` (+`<plugin>/openxr`) and `XR_ENABLE_API_LAYERS` (+`XR_APILAYER_VRKNOB_input`) before X-Plane creates its OpenXR instance (`xplane/src/xr_input.cpp`). The layer is then loaded into X-Plane's process, and the plugin calls its export `vrknob_xr_get_state()`. The module is pinned because the loader frees layers with their instance.
  - The layer adds its own action set: one pose action on `/user/hand/{left,right}/input/aim/pose`, added to every controller profile X-Plane suggests, to its attach and to its sync. It locates both aim poses **in VIEW space** in `xrWaitFrame`. The plugin attaches them to `pilots_head_*` (with `pilots_head_phi`) via `pointer_ray()`.
  - **Never break the app:** a call carrying VRKnob's additions that the runtime rejects is retried unchanged, and the layer disables itself. Processes other than X-Plane get a pure pass-through. Only OpenXR 1.0 calls (`XR_API_VERSION_1_0`); headers in `third_party/openxr/` (1.1.65, MIT).
  - **Controller buttons** (bridge v2): own boolean/vector2 actions on the Touch profile (B/Y, A/X, stick click, trigger, grip, thumbstick) + a haptic output, read after every `xrSyncActions`. `HandClaims` (`layer_logic`): a press/deflection that starts while the grip is held is VRKnob's until it ends; the grip itself is hidden while the hand is enabled. The layer records X-Plane's actions (`xrCreateAction`) and bindings, maps them to inputs per hand's current profile (`bound_input()`), and its `xrGetActionState*` hooks report released/zero for claimed inputs (`mask_for()`: a both-hands query gets the other hand's state) with consistent `changedSinceLastSync` (`StateTrack`). The plugin sends the mapping with `vrknob_xr_configure()` (until then nothing is hidden) and reads claimed press/release counters; vibrations go through `vrknob_xr_haptic()` and are applied at the next sync. Probe lines in `VRKnob_xr.log` (`probe:`, `app action`, `app binding`) show what X-Plane reads.
  - `tests/test_xr_layer.cpp` loads the real layer (`.so` on Linux) against a fake loader and runtime. Extend it with every new hook; `VRKNOB_XR_ANY_PROCESS=1` lifts the X-Plane-only check for tests.
- Draw callbacks (especially `xplm_Phase_Modern3D`) are expensive. Register them only while they're actually needed, as the head probe does.
- **3D overlays use XPLMInstance**, not OpenGL: OpenGL drawing from `xplm_Phase_Modern3D` showed nothing in X-Plane 12 Vulkan/VR. Generate OBJ/PNG at runtime with `core/obj_writer.h` into `<plugin>/generated/` (numbers in OBJ text always fixed-point, never exponent notation like `8e-04`, which X-Plane doesn't parse: use `num()` / `{:.6f}`, not plain `{}`), load them with a path **relative to the X-Plane folder** and **unique per generation** (X-Plane caches objects by path), and position instances from a flight loop. Each feature has its own subfolder (`generated/ctl` controller, `generated/probe` head probe). To change an overlay's colour or size, use object variants switched by the instance dataref `vrknob/overlay/variant` (`make_obj8_variants`), which is registered before any object loads; don't re-create instances for that. Create/destroy instances in a `BeforeFlightModel` flight loop (X-Plane warns otherwise); set their positions in an `AfterFlightModel` loop.
- **Aircraft whose plugin handles clicks** (ToLiss: `ATTR_cockpit` panel clicks hit-tested from `sim/graphics/view/click_3d_x/y_pixels`, no OBJ manipulator) can't be found automatically. Users add targets with `vrknob/add_control` (profile entry with `"add": {"at", "radius"}`, identity = label, implied match `"added"`). Added controls have one part with `object = manip = -1`. Always get a part's manipulator through `part_manip(model, part)`, which returns an empty one for them; never index `model.objects[part.object]` directly. They come after the manipulator controls in `Cockpit::controls`.
- **Profile `static_datarefs`:** geometry moved only by these datarefs is put into the occlusion scene, posed at the build value. If one of them changes, `scene_visibility_changes` counts its triangles, which triggers a rebuild. The ToLiss needs `ckpt/panelsCheck`, which rotates about 313k nearby panel triangles; without it, gaze and added controls land on the walls behind the panels. `Cockpit::moving_tris` (printed by `obj8dump --controls`) lists the datarefs that keep the most nearby geometry out of the scene.
- **Profile `dataref_values`** fix dataref values for VRKnob's own evaluation (hide/show, posing): `build_cockpit` wraps the ValueFn, and `update_dynamic` and `scene_visibility_changes` apply `Cockpit::value_overrides`. The ToLiss uses it for `1-sim/vrManipsVisible` (1 in VR hides 75 manipulators). `1-sim/…` / `anim/…` / `ckpt/…` are real SASL datarefs, created after the aircraft loads.
- **Scene refresh:** the occlusion scene is built once. `Cockpit::scene_chains` records the hideable static geometry; the plugin calls `scene_visibility_changes()` every 2 s and rebuilds when ≥ 200 nearby triangles changed in two checks in a row (at most every 30 s, not while locked or editing). Late SASL datarefs and in-flight option changes are caught this way.
- **Moving parts:** hotspots of parts with dataref-driven chains are re-posed by `update_dynamic()` each frame (only when inputs change); highlights don't need per-frame work because they carry a copy of the part's ANIM chain (`highlight_groups`). `CMND=` animation inputs are tracked with pass-through command handlers (`before`, return 1).
- **Gaze/head pose:** `sim/graphics/view/pilots_head_{x,y,z,psi,the,phi}` follows the HMD in VR and is **relative to the CG** in the aircraft frame (confirmed by 15 aimed marks: ≤ 1.1° error, no bias). Read it in the flight loop; don't rely on draw callbacks (Modern3D is never called in XP12 Vulkan/VR). OBJ coordinates = aircraft frame + (0, cgY, cgZ)·0.3048.
- **Tunables** (colours, timeouts, cone, modes) live in `vrknob::Settings` (`core/include/vrknob/settings.h`); read them from there and never hard-code them. Every field must also be added to the table in `core/src/settings_io.cpp` (settings.json) **and** get a row in `core/src/settings_ui.cpp` (settings window: group, label, help, step/range, `rebuild` if the cockpit/overlays must be rebuilt); a unit test fails otherwise. JSON goes through nlohmann/json, inside core `.cpp` files only.
- Paths coming from X-Plane can mix `\` and `/`; always handle both.
- Tests use doctest (`tests/`). Tests that need `xp12_files/` must skip when the files are absent. Hand-written fixtures go in `tests/fixtures/`.
- The parsers must be as lenient as X-Plane: real files contain malformed numbers and optional fields. Warn, don't fail.
- **ACF `_obj_flags`** (observed in the C172 and Zibo, undocumented): bit value 1 = drawn in the inside view, 2 = glass lighting (translucent). The gaze scene skips glass objects and, when an aircraft uses bit 1, objects without it. The same file attached twice at the same place is used once.
- **Frames:** OBJ/aircraft coordinates are metres with +x right, +y up, −z forward. ACF lengths (`_pe_xyz`, CG) are in feet.
- Style: `.clang-format` (LLVM base, 4 spaces, 100 columns), `.clang-tidy`.
