# Effects

**This is a plan, not a feature list.** Most of what follows is not built. For what the plugin actually does
today, see the [plugin manual](../plugin/README.md).

Grouped by what they probably cost, cheapest first. The groups are estimates until each effect is measured on the MPC.

**Already in the plugin, for each pad:** speed and tuning, backwards and bounce, trim, loop count and loop length,
mirror, flip, invert, colour, hue, After Dark, zoom and position, layers and mute groups, a chroma key and a luma key
with its own range and soft edge. They run on the processor, so none of them needs the graphics chip.

## 1. Nearly free: change which frame is shown

| Effect | What it does |
|---|---|
| **Stutter** | Repeats a short slice in time, from 1/4 to 1/64 |
| **Freeze** | Holds the current frame |
| **Reverse** | Runs backwards |
| **Strobe** | Blanks the picture in time. See the safety note below |
| **Frame crush** | Lowers the frame rate to 15, 8 or 4 fps |

These are the most musical effects, so they come first.

## 2. Cheap: move or fade the whole picture

| Effect | What it does |
|---|---|
| **Punch** | A quick zoom on each hit, sized by velocity |
| **Shake** | A jolt that settles |
| **Fade and dip** | To black, white or hot pink |
| **Mirror** | Flips left to right or top to bottom |

## 3. Needs the graphics chip: change every pixel

| Effect | What it does |
|---|---|
| **After Dark** | Our signature: maps shadows to plum, mids to hot pink, highlights to sunset |
| **Hue, color, contrast** | The basics |
| **Trails** | Ghosts of earlier frames |
| **Tape** | Color bleed, wobble and tracking lines |
| **Scanlines** | Subtle by default |
| **RGB split** | Pulls the colors apart on a hit |
| **Pixelate** | Big blocks, tied to a knob |
| **Kaleidoscope** | Mirrored wedges |

**After Dark, invert, color amount and chroma key don't need the graphics chip.** The stage does them on cores 0 to 2: two videos, both zoomed, recolored and keyed, take 13.6 ms a picture (**Seen, Live III**, 2026-12-23). That leaves room for 30 pictures a second.

## What can drive an effect

Velocity, a Q-Link, MPC automation, a tempo-locked LFO, or an envelope started by the note.

## Strobe safety

Flashing images can trigger seizures in people with photosensitive epilepsy. Accessibility guidance (WCAG 2.3.1) sets a limit of three flashes in any one second.

- Strobe and stutter default to three flashes a second or fewer.
- Going faster takes a deliberate setting, with a plain warning.
- The warning also belongs in the user manual, because the audience can't opt out.
