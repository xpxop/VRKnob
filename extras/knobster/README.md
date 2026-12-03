# Knobster (Sim Innovations) with VRKnob

**Untested:** written from the KnobXP documentation, not yet tried with a real Knobster. Feedback
welcome.

The Knobster (USB) doesn't show up as a joystick in X-Plane; it works only through Sim Innovations'
plugin **KnobXP**. KnobXP "modes" map the Knobster's dials and button to X-Plane commands, so a mode
can call VRKnob's commands. With the mode `VRKnob.json` active, look at any knob and turn the
Knobster:

| Knobster | VRKnob command |
| --- | --- |
| outer dial | `vrknob/cw` / `vrknob/ccw` (the knob, or the outer part of a double knob) |
| inner dial | `vrknob/cw2` / `vrknob/ccw2` (the inner knob) |
| button | `vrknob/push` (btn 1; a short click when released) |

One mode covers every knob in the cockpit, instead of one KnobXP mode per radio.

## Setup

1. Install KnobXP (Sim Innovations; Knobster V2 only, not together with Air Manager / Air Player).
2. Copy `VRKnob.json` to the KnobXP **modes** folder, next to the predefined modes (`.json` files).
   The KnobXP documentation gives it as `C:\Users\<your name>\KnobXP\modes\` on Windows; that is
   not the plugin itself, which X-Plane loads from `X-Plane 12/Resources/plugins/KnobXP/`. The
   documentation gives no modes path for macOS / Linux: look for a `modes` folder inside the plugin
   folder there (and on Windows, if there is none in your user folder).
3. In X-Plane: **Plugins > KnobXP > Settings**, switch the mode "VRKnob (look at a knob)" on for the
   aircraft (KnobXP stores this per aircraft) and select it (click it, or hold the Knobster button
   for half a second).
4. Look at the heading bug and turn the Knobster.

Acceleration is off in the mode (`1`): VRKnob does its own encoder acceleration (**Settings >
Encoder**), and KnobXP's would send bursts of commands that X-Plane runs only once per frame.

If nothing happens, `Log.txt` shows whether the commands arrive: `VRKnob: ACT cw …` or
`VRKnob: INPUT cw ignored: …`.

Source: [KnobXP documentation](https://docs.siminnovations.com/knobster/knobxp/).
