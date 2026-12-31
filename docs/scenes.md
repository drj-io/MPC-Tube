# Scenes and notes

A **scene** is one video plus everything about how it plays. One note triggers one scene. A **set** is a full map of up to 128 scenes, saved with the MPC project.

**This is the design we were building towards, not a feature list.** Most of it is built, some of it differently, and a
few settings here were dropped or renamed on the way. For what the plugin actually does today, see the
[plugin manual](../plugin/README.md).

## What's in a scene

| Setting | Choices | Default |
|---|---|---|
| Video | A converted clip | None |
| Trigger | **Hold** plays while the note is held. **One-shot** plays to the end. **Loop** toggles on and off | Hold |
| In and out points | Any frame | Whole clip |
| Start from | In point, where it left off, or a random frame | In point |
| Direction | Forward, reverse, ping-pong | Forward |
| Speed | 25% to 400%, or locked to tempo as a number of beats | 100% |
| Fit | Fill, fit, stretch | Fill |
| Layer | Bottom or top | Bottom |
| Blend | Normal, add, screen, multiply | Normal |
| Mute group | Off, or 1 to 32, as on the MPC's drum pads. A new note in a group cuts the old one | 1 |
| Fade in and out | 0 to 2000 ms | 0 |
| Effects | Up to three, in order | None |
| Velocity moves | Nothing, brightness, zoom, speed, or an effect amount | Brightness |

With the defaults every pad cuts to its own video, which is what most people will expect on the first hit.

## When two notes land together

1. Scenes in the same mute group: the last note wins.
2. Different groups: they stack, up to **two** videos at once. That limit is a starting guess until we measure the hardware.
3. A third video replaces the oldest one.
4. When the top video ends, the one underneath is still running.
5. When nothing is playing, show the idle scene: black, the last frame, or a chosen loop.

## Notes and pads

- **Pads don't have fixed notes.** The mockup uses 36 to 51, but in our first pad test on the XL a MIDI track sent 28, 30, 31, 33, 35, 36, 38 and 40, which looks like a scale setting. Scenes belong to notes, and we need an easy "hit the pad you want" way to assign them.
- Banks reach the rest of the 128 notes.
- **MIDI channel can't pick the bank on the normal route.** The MPC hands a plugin every note-on on channel 1, whatever channel it was sent on. Our plugin notes traced this on hardware. A separate MIDI port owned by MPC Tube would keep the channels, and is a possible later addition.

## Automation and Q-Links

128 scenes with 20 settings each would be 2,560 parameters, far too many for the MPC to show. Instead:

- **Scene settings** are saved as one block of data in the project.
- **Focus controls** edit whichever scene you hit last.
- **16 performance macros** are real parameters, so they can be automated and put on Q-Links. Each one can move a setting in one scene or in all of them.

## Example set file

```json
{
  "version": 1,
  "name": "Neon Night",
  "idle": { "mode": "black" },
  "scenes": {
    "41": {
      "clip": "neon-drive",
      "trigger": "oneshot",
      "in": 36, "out": 156,
      "speed": { "beats": 4 },
      "layer": "bottom",
      "blend": "normal",
      "group": 1,
      "velocity": "brightness",
      "effects": [{ "type": "trails", "amount": 0.4 }]
    }
  }
}
```

In and out are frame numbers, so the cut lands on the same frame every time.
