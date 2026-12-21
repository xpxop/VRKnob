# MSFS 2024: virtual controller (in development)

MSFS 2024 aircraft files are encrypted, so VRKnob can't find knobs from them as it does in
X-Plane. Instead, VRKnob's OpenXR layer (`xrlayer/`) aims MSFS's own VR controller laser with the
pilot's gaze; holding it there while the pilot turns the control is the next step. MSFS itself
finds, highlights and operates the control.

Plan and status: `project_plan.md` §8 M4. The code is in `xrlayer/` (`layer_observe.cpp`); the
test build is staged in `dist/VRKnob-MSFS/`. This folder holds notes.
