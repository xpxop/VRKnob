# Plan: "Look-and-turn" VR knob plugin for X-Plane 12 and MSFS 2024

## Context
In VR, using cockpit knobs with controllers or a mouse is fiddly. The goal is a plugin that:
1. works out which cockpit control (knob, button, lever) the pilot is looking at, from the head-centre ray or eye tracking;
2. works out what that control changes (dataref, command, or MSFS input event);
3. sends input from a physical device (one encoder plus a few buttons) to that control;
4. **locks** onto that control when the encoder or a button is first used, and keeps it locked while input keeps coming in. The lock lasts until a configurable timeout passes with no input, wherever the pilot looks in the meantime.

This is a greenfield project. There is no existing code to reuse.

> Research note: this cloud session could not reach developer.x-plane.com (the network blocks it), so I could not read the SDK pages directly. The API facts below come from web-search excerpts of the official docs plus my own knowledge of XPLM 4.x. Items marked **[verify]** must be confirmed in spike 0.

---

## 1. Feasibility verdict

### X-Plane 12: feasible, but not through the plugin API alone
What the XPLM SDK (4.x) **does** provide:
- **Head and camera pose:** `XPLMReadCameraPosition()` (XPLMCamera) and the datarefs `sim/graphics/view/pilots_head_x/y/z` and `pilots_head_psi/the/phi`. The docs say to move the pilot's head through these datarefs rather than the camera API. `sim/graphics/VR/enabled` tells you whether VR is active. **[verify]** that the head datarefs, or the camera read, follow the live HMD pose in VR rather than only the seated eye point.
- **Reading and writing any dataref, including other plugins' datarefs:** `XPLMFindDataRef` and `XPLMGet/SetData*`.
- **Firing any command:** `XPLMFindCommand`, `XPLMCommandOnce/Begin/End`.
- **Creating your own commands:** `XPLMCreateCommand`, so the physical device can be bound through X-Plane's normal joystick or keyboard settings.
- **VR windows:** `xplm_WindowVR` for an on-screen display. You can't choose where the window appears in VR; the user places it.
- **3D markers:** `XPLMInstance` can place OBJ instances, for example a highlight ring.

What the SDK does **not** provide (your suspicion is right):
- There is no API for "which manipulator is under this ray or the cursor".
- There is no way to list the cockpit's manipulators or their geometry.
- There is no eye-tracking API.
- There is no hover or click callback for 3D cockpit manipulators.

**The workaround that makes it possible:** X-Plane aircraft are open text files.
- The `.acf` file lists the aircraft's objects and where they sit.
- The cockpit `.obj` files (OBJ8 format, publicly documented) hold every clickable area as:
  - triangles (`TRIS`), with
  - the transforms that animate them (`ANIM_rotate`, `ANIM_trans`, `ANIM_hide`, `ANIM_show`, each driven by a dataref), and
  - an `ATTR_manip_*` line that names the **exact dataref or command** the control uses. Examples: `ATTR_manip_command_knob cw ccw`, `ATTR_manip_axis_knob min max click wheel dataref`, `ATTR_manip_toggle`, `ATTR_manip_push`, `ATTR_manip_drag_rotate`, `ATTR_manip_wheel`.

The plugin can therefore parse the cockpit OBJ, rebuild the clickable geometry each frame from live datarefs, and cast its own gaze ray against it. This gives target identification **and** the dataref binding together, which is exactly what you want.

Risks:
- Some payware moves logic into plugins, for example custom commands handled in SASL or Lua. That is fine: the OBJ still names the command.
- A few aircraft build their geometry or panels at runtime, or obfuscate their files. These need manual profiles.

### MSFS 2024: partly feasible, and harder
- There is no in-process plugin with access to the scene. You get **SimConnect**, an external application, plus sandboxed **WASM** modules.
- **Driving controls is good:** the Input Events API (`SimConnect_EnumerateInputEvents`, `SetInputEvent`, `SubscribeInputEvent`), and in WASM, `execute_calculator_code` for `B:`, `K:` and `L:` variables. Known problems:
  - enumeration only lists SET-type events and needs Developer Mode;
  - enumeration has thrown an exception on some aircraft, such as the PMDG 737.
- **Head pose:** there is a new Camera API, but it is still a draft, has breaking changes, and its behaviour in VR is unclear. **[verify]**
- **Finding the target from geometry is mostly not possible:** marketplace and streamed aircraft are encrypted, so the glTF models and behaviour XML can't be read.
- **Workable route: a "teach mode".** While aircraft-specific data is being recorded:
  1. The pilot looks at a control and operates it once with a VR controller or the mouse.
  2. The bridge sees which input event or variable changed, through `SubscribeInputEvent` or by watching L-vars.
  3. It saves the gaze direction in cockpit coordinates against that event.

  At runtime, the nearest recorded entry by angle wins. Profiles can be shared per aircraft.

### Eye tracking (both sims)
Neither sim gives plugins access to eye gaze. The workaround is an **OpenXR API layer** (Windows) that sits between the sim and the VR runtime:
- It reads `XR_EXT_eye_gaze_interaction`, or vendor eye-tracking extensions, and the HMD pose.
- It publishes the **gaze direction relative to the head** through shared memory.
- The plugin applies that direction to the sim's own head pose, so no calibration between coordinate spaces is needed.

Prior art: mbucchia's OpenXR-Eye-Trackers layer, now archived, which supported Quest Pro, Varjo, Pimax and others. X-Plane 12 runs OpenXR on Vulkan; a layer that only reads poses doesn't need to touch rendering, so it should work. **[verify]**

Eye trackers are accurate to about 1–2°, so target selection must snap to the nearest control within an angular cone instead of needing an exact triangle hit. Head-centre gaze needs this too.

---

## 2. Architecture

```
 physical device (encoder + buttons, USB HID / joystick)
          │
          ▼
 ┌────────────── core (C++17, sim-independent) ───────────────┐
 │ GazeSource ─► TargetResolver ─► LockStateMachine ─► Actuator │
 │ (head/eye ray)  (control map +    (IDLE/LOCKED,    (abstract │
 │                 angular snapping)  timeout)         binding)  │
 └─────────────────────────────────────────────────────────────┘
      ▲ X-Plane adapter (XPLM plugin)     ▲ MSFS adapter (SimConnect exe + WASM)
      ▲ optional: OpenXR gaze layer → shared memory
```

### Repository layout (proposed)
- `core/`: math (rays, quaternions, a bounding-volume hierarchy), `ControlMap`, `TargetResolver`, `LockStateMachine`, the profile format (JSON), unit tests.
- `xplane/`: XPLM plugin built with CMake for Windows, macOS and Linux. Contains the ACF and OBJ8 parsers, the animation evaluator, the actuator and the VR overlay.
- `msfs/bridge/`: external SimConnect application (gaze, device, teach mode).
- `msfs/wasm/`: small WASM module that runs calculator code sent through SimConnect client data, the same pattern MobiFlight uses.
- `openxr-layer/`: optional Windows API layer that exports head and eye pose.
- `firmware/`: optional RP2040 or Pro Micro firmware that makes the encoder and buttons show up as a USB HID joystick.

### Input device
Recommended: the encoder shows up as joystick buttons (CW, CCW, push, plus extra buttons).
- In X-Plane, these are bound to the plugin's own commands (`vrknob/cw`, `vrknob/ccw`, `vrknob/push`, `vrknob/btn1`…).
- In MSFS, the bridge reads them directly through HID.

This avoids custom drivers in X-Plane, and any off-the-shelf encoder box works. Encoder acceleration (several steps when spun fast) is handled in the core.

### Lock state machine (core)
- `IDLE`: show the current candidate (highlight only).
- On the **first** encoder tick or button press:
  - lock onto the current candidate (if there is none, ignore the input or play a "no target" tone);
  - pass that first input through to the control.
- `LOCKED(target, last_input_time)`:
  - every input goes to the locked target and resets the timer;
  - gaze is ignored.
- When `now - last_input_time > timeout` (configurable, default 1.5 s), go back to `IDLE`.
- Options:
  - long-press to release straight away;
  - double-press to "pin" the lock with no timeout;
  - a separate timeout for push buttons.

### Target resolution
- Each frame, build the gaze ray in aircraft coordinates.
- **Score** every candidate control by its angular distance to the ray: use 0 for a direct triangle hit, otherwise the angle to the control's bounding sphere.
- Reject anything blocked by a nearer hit and anything outside the cone (default 3°).
- Add **hysteresis** so the candidate doesn't flicker between neighbouring controls.
- Smooth eye-tracking samples with a 1€ filter.

---

## 3. X-Plane implementation details

1. **Loading the aircraft**, on `XPLM_MSG_PLANE_LOADED` or on livery or aircraft change:
   - Get the `.acf` path with `XPLMGetNthAircraftModel(0, …)`.
   - Parse the object list: each object's file, its offset from the aircraft reference point, its rotation, and whether it is drawn as cockpit or interior. **[verify]** the exact `P _obja/...` key names against the ACF format notes.
2. **OBJ8 parser:** read `VT` and `IDX`, the `ANIM_begin/end` hierarchy, `ANIM_rotate`, `ANIM_trans`, `ANIM_hide`, `ANIM_show` with their keyframe tables, the `ATTR_manip_*` state, `ATTR_manip_wheel`, `ATTR_axis_detented`, and `TRIS`.
   - Output: a list of `Manipulator {triangles, anim_chain, type, dataref|commands, min/max/step}`.
   - Ignore triangles where `ATTR_manip_none` or `noop` is active.
3. **Per frame**, using a flight-loop callback:
   - Look up dataref handles once at load and cache them.
   - Read the animation datarefs and evaluate each manipulator's transform. Only clickable triangles are processed, usually a few thousand, which is cheap.
   - Refresh the BVH, or test transformed bounding spheres first.
4. **Gaze ray:** take the head position and angles from `pilots_head_*` (aircraft-relative) **[verify in VR]**. If those don't track the HMD, use `XPLMReadCameraPosition` (world coordinates) plus the aircraft's `local_x/y/z` and orientation quaternion `q`. Then apply the eye offset from the OpenXR layer when it is available.
5. **Actuator**, mapping each manipulator type to encoder and button behaviour:
   - `command_knob`, `command_knob2`: CW/CCW → `XPLMCommandOnce(cw|ccw)`.
   - `axis_knob`, `drag_rotate`, `drag_axis`, `delta`, `wrap`: step the dataref by `ATTR_manip_wheel`'s delta, or by `(max-min)/N`. Clamp, or wrap for `wrap`. Respect detents.
   - `toggle`, `radio`, `push`, `command`: push button → set the value, or `CommandBegin/End` held for as long as the button is held.
   - `drag_xy` and unknown types: fall back to the per-aircraft profile override.
   - Datarefs owned by other plugins are written through `XPLMSetData*` if they are writable. Read-only ones are flagged in the overlay.
6. **Feedback:**
   - An `XPLMInstance` marker OBJ at the target's centre; its position comes from the plugin's own datarefs.
   - A small `xplm_WindowVR` showing "🔒 HDG knob · 245°" and the lock countdown.
   - An optional click sound through the XPLMSound API.
7. **Profiles:** a JSON file per aircraft that can rename controls, add or adjust bindings (step sizes, acceleration), exclude controls, or add manual entries for controls that can't be parsed.
8. **Development loop:** in **desktop 3D cockpit mode** the head datarefs follow mouse-look and TrackIR. Most development can happen without a headset, with a centre-screen crosshair standing in for gaze.

## 4. MSFS 2024 implementation details
1. **Bridge application** (C++ SimConnect): connect, detect the loaded aircraft (`ATC MODEL` / title), and load the matching profile.
2. **Gaze:** from the Camera API if it reports the VR head pose **[verify]**. Otherwise from the OpenXR layer's HMD pose, mapped into cockpit coordinates with a one-time "look at and press" calibration on three reference controls, saved per aircraft.
3. **Teach mode:**
   - Subscribe to all input events (`SubscribeInputEvent`), plus watch a curated list of L-vars from WASM.
   - When the user operates a control, save `(gaze direction, event hash or variable, value type, step)`.
4. **Actuator:**
   - SET-type input events: `SetInputEvent` with the current value ± step.
   - INC/DEC, K: and L: events: WASM `execute_calculator_code`.
5. **Feedback:** a toolbar panel (HTML/JS) or a VR-visible in-game panel showing the locked control.

## 5. Milestones
0. **Spikes (about 1–2 weeks).** Each answers a question that could change the plan:
   - (a) Log `pilots_head_*` and `XPLMReadCameraPosition` in X-Plane 12 VR while moving your head. Do they follow the HMD?
   - (b) Parse the Laminar C172 and 737 cockpit OBJs and print the manipulators with their bindings.
   - (c) MSFS: do Camera API values change with VR head movement?
   - (d) Can an OpenXR layer read eye gaze while X-Plane 12 is running?
1. **X-Plane MVP:** head-centre gaze, static geometry (no animation), `command_knob` + `axis_knob` + `toggle`, encoder through plugin commands, lock and timeout, VR window.
2. **X-Plane complete:** animation evaluation (moving levers, hidden covers), every manipulator type, marker instance, angular snapping and hysteresis, profiles.
3. **Eye tracking:** OpenXR layer plus the gaze filter.
4. **MSFS bridge:** WASM actuator, teach mode, profiles.
5. **Polish:** encoder acceleration, sounds, sharing community profiles.

## 6. Verification
- **Unit tests (core):**
  - ray–triangle and cone scoring;
  - lock state machine with an injected clock (timeout, re-lock, long-press);
  - OBJ8 parser against saved snippets of Laminar OBJs (expected manipulator count and bindings).
- **X-Plane desktop:**
  - With the crosshair on and mouse-look, point at the C172 heading bug and turn the encoder.
  - Check the dataref changes in DataRefTool.
  - Look away mid-turn: it should stay locked. Wait past the timeout, then look at the OBS knob and turn: it should lock onto the new knob.
- **X-Plane VR:** the same scenario in the headset; then with eye tracking on a headset that has it.
- **Payware smoke test:** Zibo 737 and a ToLiss aircraft. Record which controls resolve and which need profile overrides.
- **MSFS:** teach five controls on a default aircraft, then repeat the lock-and-turn scenario. Check the values in the Behaviors debug window.
