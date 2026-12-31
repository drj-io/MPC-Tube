# Roadmap

Each step has a pass mark. We don't start the next one until it's met.

## 0. The look. Done

Style guide, VS Code theme and these docs.

## 1. One video on the glass

**The make-or-break test.** If this fails, the plan changes.

1. ~~Check the display layers on the XL and Live III, read-only.~~ Done 2026-12-22: both have seven idle layers above the MPC's own.
2. ~~On the XL, put a still picture on a spare layer for a few seconds, then take it away again.~~ Done 2026-12-22 without restarting the MPC app. See [hello-glass](../spikes/hello-glass/README.md).
3. ~~Loop ready-made frames at up to 30 fps with the MPC idle.~~ Done 2026-12-22 on the XL: no dropped frames. See [moving-glass](../spikes/moving-glass/README.md).
4. ~~Run the same loop while someone uses the MPC's screen and plays a project.~~ Done 2026-12-22 on the XL: music fine, 4.7% of frames dropped.
5. ~~Play one looping MP4 with ordinary software decoding.~~ Done 2026-12-22 on the XL with the MPC idle: no dropped frames. See the [player](../player/README.md).
6. ~~Repeat with someone using the MPC.~~ Done 2026-12-22 on the XL: 0.4% of frames dropped. Still to do: a heavy project and real camera footage.
7. Run for 10 minutes and measure pad timing.
8. Repeat on the Live III.

The hardware decoder can wait. Software decoding used about 40% of one small core for one clip, so we only need it if two clips at once, or real footage, prove too much.

**Pass:** 30 fps for 10 minutes, no audio dropouts, no measurable delay to pad hits, and the MPC's own screen comes back cleanly.

**If the separate layer fails:** paint over the MPC's picture (Route B in [architecture](architecture.md)). **If both fail:** use the same player on a second screen or a computer, with the MPC still sending the notes.

Before each test: save the open project. These tests shouldn't restart the MPC app, but they share its display connection, and a mistake could crash it.

## 2. Hit a pad, get a picture

- ~~Prototype: four scenes from pads, through a MIDI track.~~ Done 2026-12-22 on the XL: 82 hits, all shown. See the [player](../player/README.md)
- ~~Get slow hits under the goal.~~ Done 2026-12-23 on the XL: all 511 hits shown were within 36 ms. The prototype managed 67%
- The [instrument plugin](../plugin/README.md), talking to the player: done, running on the XL since 2026-12-23
- ~~Cutting instantly between scenes.~~ Measured on the XL 2026-12-23: 9.8 ms on average, 18.4 ms at worst
- All four note sources: pads, external gear, a recorded clip, another track

**Pass:** the first frame shows within about 36 ms of the note, filmed in slow motion with the pad in shot.

## 3. The full map

- ~~A test on the Live III: see-through video, a small window, two videos mixed.~~ Done 2026-12-23, no dropped frames. See [keyed-glass](../spikes/keyed-glass/README.md)
- Browse to a folder, put its videos on pads. Works on the Live III (2026-12-23). The plugin makes its own copies, so there's no Mac converter
- Settings for each pad: start and stop, play style, speed, flips, color, zoom. Works on the Live III (2026-12-23)
- Drag the video list to scroll. Works on the Live III
- The PADS page follows the MPC's pads, in banks A to H. **Set A1** lines it up. Works on the Live III
- STOP with nothing running stops every video. Works on the Live III (2026-12-23)
- Two videos at once, layers, chroma key, and **mute groups** as on the MPC's drum pads. Works on the Live III (2026-12-23). With small portrait clips, keyed and layered, 0.4.1 dropped about 5% of its frames there, because enlarging and keying were slow. 0.4.2 does both 2 to 3 times faster, and dropped 1 frame in 81 hits there
- One video on a pad. Versions 0.5.0 to 0.5.3 could hold four, picked by cycle, velocity or random. It worked on the Live III, but it was confusing to use, so 0.6.0 takes it out (2026-12-24)
- The wheel and its push work the list on VIDEOS (0.6.0). Works on the Live III (2026-12-24)
- Copy a pad, video and all, onto an empty one (0.6.1). Works on the Live III (2026-12-24)
- The selected pad and its place in the bank, at the top right of every page (0.6.2). Works on the Live III (2026-12-24)
- A tapped video replaces one pad's video at most, and Undo (0.6.3). Works on the Live III (2026-12-24)
- VIDEOS shows the selected pad's video, and a tap changes it. Start and Stop show their picture while videos play (0.6.4). Works on the Live III (2026-12-24)
- A luma key: only a range of brightness stays, or everything but that range (0.6.5). Works on the Live III (2026-12-24)
- Play buttons for previewing: one on each filled pad, and the preview window on every page for the selected pad (0.6.6). Works on the Live III (2026-12-24)
- Hue on LOOK, and a loop count and direction (forward, backwards or bounce) on PLAY (0.6.7). Works on the XL (2026-12-24)
- Hitting a looping pad again starts it over, and its loop count too. Until 0.6.7 that stopped it (0.6.8). Works on the XL (2026-12-24)
- Download from YouTube: paste a link on a phone, and the MPC downloads it into the folder in use (0.7.0). Downloads work on a Mac, and the page and code work on the Live III. To do: a download on an MPC, and one while videos play
- Sound: a video's own sound plays through the plugin's track, with a level per pad and one over all of them, on a SOUND page of its own (0.8.0). Downloads fetch the sound in a second pass and keep it beside the video, because YouTube has no combined stream above 360 lines. Seen working on the XL. To do: it has not been played against a sequence on the Live III
- Tuning: Semi and Fine on SOUND tune the sound and speed the video up and down with it, as a sampler does (0.8.1). It is Speed in another unit, and the two stay in step. Turning either one while a pad plays keeps its place rather than starting it over
- Two pads struck at the same tick in a sequence both play (0.8.2). The stage took only the newest hit out of each pass of its loop, which a chord loses; a hit landing on one already waiting now starts a pass later instead
- The wheel moves the selected pad from any page, by touching the pad at the top right (0.8.2)
- The sound ring no longer runs short (0.8.3). A real session on the Live III found it short 8 times in 8525 hits, where 12 ms of it was the whole budget for a stall. It now holds 120 ms, and a hit is written over the part of it still to be played instead of queueing behind it, so the depth costs no latency
- Backwards and Bounce play their sound too (0.8.4), reversed and bouncing with the picture. Nothing is decoded backwards: the ready copy holds plain samples, so running one the other way is a step of its own sign through the same file
- The selected pad at the top right really takes the wheel (0.8.5 to 0.8.7). It was an empty component laid over the name and grid, and the MPC never gave an empty one the focus; the parts moved inside it, it draws a ring while it holds the wheel, and it steps a pad at a time over empty pads as well
- A pad starts with Behind on the MPC's own screen (0.8.8), not black. Projects saved before this keep whatever each pad already had
- **All stop** on a pad (0.8.9): a pad with no video on it that gives the MPC's screen back, like pressing STOP. A pad can be stopped from a pad now, and from a sequence, without reaching for the transport. The pad holds no video, nothing can land on it by accident, and Clear takes it off again
- The preview plays in whichever corner of the screen you choose (0.8.9), so it keeps out of the way of whatever the MPC itself is showing. Tap the corner of the preview's window, on any page. Lower left is where our own pages draw that window, and where it starts
- A dice at the top right of PLAY and of LOOK (0.8.9) rolls every setting on that page at once, for the selected pad. The ranges are the ones worth landing on rather than the whole of each slider: Speed stays within an octave either way, the trim keeps at least half of what is left of the clip, Zoom goes to 250%, and Invert comes up about one roll in four. Undo on PADS takes a roll back
- **Backwards over a loop length** (0.9.2): the loop is the piece at the end of what you see, so backwards it repeats the pictures nearest the start and carries on from where the first time through left off, instead of jumping to the far end
- **Bounce over a loop length, and a code that doesn't linger** (0.9.1): a bounce with a loop length used to run the whole trim there and back before the piece ever came round; it now turns at the stop and bounces only the piece. The phone's download code comes off the MPC's screen once a phone has the page, or after 90 seconds if none does
- **Loop length** (0.9.0): how much of the trim one time round plays, counted back from the stop, so a shorter one starts the loop later. The first time through still plays the whole trim. The four settings pages lost ten pixels a row to make space for it, which leaves room for one more setting on each
- A LOADING picture, with the percentage, when you hit a pad whose copy isn't ready (0.5.3). Works on the Live III in Preview and Full (2026-12-24)
- ~~Picking by where you hit the pad (X/Y).~~ Not possible on these machines, settled 2026-12-26. The MPC's own programs do read pad position, as Mod Matrix sources, but nothing passes it to a plugin: MPE is not offered on a plugin track, and the port that does carry it is held by the MPC app. See [architecture](architecture.md). Four zones on a pad were built on top of this and dropped, because without the corners the zone has to be picked on the screen: branch `pad-zones`. The version worth having is 0.5.0's, which chose between a pad's videos on every hit by cycle, velocity or random
- Sets saved with the project

**Pass:** build a 16-video set from scratch in under 10 minutes, reboot, and it all comes back.

## 4. Make it move

- The nearly free effects: stutter, freeze, reverse, frame crush, strobe
- Two layers with blending
- 16 macros on Q-Links, with automation

**Pass:** play a whole song's visuals live, using only the MPC.

## 5. Make it gorgeous

- After Dark, trails, tape and the other graphics-chip effects
- The editing pages from the style guide
- An installer, an uninstaller and a short manual

## Open questions

| Question | Settled by |
|---|---|
| What caused the five dropped frames at the start of the busy test? | Step 1 |
| Can software decoding run two clips at once? If not, can the hardware decoder? | Step 4 |
| How much memory is free with a big project open? | Step 1 |
| Can the player use the graphics chip? | Before step 5 |
| ~~Should a video's own sound ever play, perhaps as a sample on the same note?~~ | Yes, in 0.8.0. Not as a sample: the stage mixes it and the plugin copies it out of a ring, so the MPC's own mixer has it. Backwards and Bounce were silent until 0.8.4, when it turned out the copy's plain samples run either way for nothing |
| Do the older 32-bit MPCs matter? They're much slower and would need their own build | After step 4 |
