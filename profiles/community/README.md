# Community profiles

Profiles in this folder ship with VRKnob. They're used for an aircraft when you have no own
profile (`profiles/<aircraft>.json`) for it. Every VRKnob update replaces this folder, so **don't
edit files here**: edit in the sim (the editors write your own profile, starting as a copy of the
community one) or copy the file one folder up and edit that.

## Sharing a profile

A good profile makes an aircraft work well with VRKnob out of the box: knobs that turn the right way,
concentric knobs with the often-used value on `cw`/`ccw`, clickspots that should never take the gaze
ignored, useful group names. If you made one, please share it.

1. **Start from the sim.** Fly the aircraft, fix what bothers you with **Edit looked-at control...**
   and **Edit all controls for this aircraft...**. Your profile is `profiles/<aircraft>.json` in the
   VRKnob plugin folder.
2. **Keep it small.** Only entries that change something belong in it (the editors already drop
   entries that change nothing). Don't paste the whole template from `profiles/templates/`.
3. **File name** = the `.acf` file name without extension, exactly (`b738_4k.json` for
   `b738_4k.acf`). If an aircraft ships several `.acf` files with the same cockpit, say so in
   `_about`; one file per `.acf` is still needed. If another aircraft in this folder already has
   that `.acf` name, use `<aircraft> (<studio>).json`, e.g. `a321 (Other Studio).json`.
4. **Describe it** at the top of the file:
   ```json
   {
     "_about": "VRKnob profile for the <aircraft> by <developer>. What it changes, in one or two sentences.",
     "_tested": "<aircraft> <version>, X-Plane <version> (<VR/desktop>), VRKnob <version>",
     "version": 1,
     "aircraft": { "studio": "...", "author": "...", "name": "..." },
     ...
   ```
   `aircraft` is required: VRKnob uses the profile only for an aircraft with the same studio and
   author (`acf/_studio`, `acf/_author` in the `.acf`). Profiles saved in the sim already have it.
   Add a `"_note"` to entries whose reason isn't obvious (`"swap": true` on a concentric knob,
   an ignored hotspot). Keys starting with `_` are kept by the editors and ignored by VRKnob.
   VRKnob's version is shown in **Plugins > VRKnob** (bottom line), in the Plugin Admin and in
   `Log.txt` (`VRKnob: version …`).
5. **Check it.** After **Reload settings and profile**, `Log.txt` must show
   `VRKnob: profile <aircraft>.json: loaded` and no warnings about it: search the log for
   `profile` (unknown keys, bad values, `selects no control`, commands or datarefs that don't exist).
6. **Send it** as a pull request to <https://github.com/xpxop/VRKnob> that adds
   `profiles/community/<aircraft>.json`, or attach the file to an issue there. Mention the aircraft's
   version; a profile for a different version may not match. By sending a profile you agree that it is
   distributed under VRKnob's MIT licence.

**Please don't include** files or content from the aircraft itself (OBJs, textures, the template
with its full control list). A profile only names controls (`label`, `match`), commands and datarefs.

## Updating an existing community profile

Aircraft updates can rename controls or commands. The log then lists entries that match no control
and missing commands. Fix those, update `_tested` and send the new version the same way.
