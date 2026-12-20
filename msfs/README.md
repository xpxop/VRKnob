# MSFS 2024: virtual controller (in planning)

MSFS 2024 aircraft files are encrypted, so VRKnob can't find knobs from them as it does in
X-Plane. Instead, VRKnob's OpenXR layer (`xrlayer/`) is planned to aim MSFS's own VR controller
laser with the pilot's gaze and to hold it there while the pilot turns the control. MSFS itself
finds, highlights and operates the control.

Plan and status: `project_plan.md` §8 M4. The code will live in `xrlayer/`; this folder holds notes.
