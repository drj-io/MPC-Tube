# Version history

Every version of the MPC Tube plugin, and what was seen working on a real device. The dates and device names are the
record of what is proven, in the sense `docs/architecture.md` uses: **Seen** on the named device on that date.

The current version and what it does are in the [plugin manual](../plugin/README.md). What is coming is in the
[roadmap](roadmap.md).

- Version 0.1, with four built-in scenes, runs on an MPC XL.
- Version 0.2.0 adds your own videos and is installed on an MPC Live III.
- Version 0.2.1 adds the corner preview and the new page layout, and runs there too.
- Version 0.2.2 shows the built-in scenes before the first hit, and plays real screen recordings there.
- Version 0.3.0 adds settings for each pad. It runs on the Live III, except that STOP with nothing running didn't clear the video.
- Version 0.3.1 fixed that, and works there.
- Version 0.3.3 lines the pad page up with a drum program's pads, and runs there too.
- Version 0.4.0 adds layers, mute groups and a chroma key. It runs on the Live III.
- Version 0.4.2 draws enlarged, keyed and layered videos 2 to 3 times faster on the Live III, where all 74 fast cuts in a test session were within 36 ms.
- Version 0.5.0 puts up to four videos on a pad. It passes its tests on a Mac, and is loaded on the Live III.
- Version 0.5.1 also remembers which video the next one goes in as. Adding a second video was hard to find there: the Video 2 button on PLAY did nothing until the pad had one.
- Version 0.5.2 replaces that with **Replace** and **Add** on VIDEOS and a list of the pad's videos on every pad page, and each page only shows the buttons that do something.
- Version 0.5.3 shows a LOADING picture when you hit a pad whose video isn't ready yet. Both run on the Live III (2026-12-24), where adding, cycling and removing videos and the LOADING picture were all seen working.
- Version 0.6.0 goes back to one video on a pad, because several were confusing to use, and the pages are simpler for it. The wheel and its push now work the list on VIDEOS. It runs on the Live III (2026-12-24), where turning the wheel and picking a video with its push both work. It is on the XL too.
- Version 0.6.1 lets you select an empty pad, and Paste puts the video there as well as its settings. Seen working on the Live III (2026-12-24), and it runs on the XL.
- Version 0.6.2 shows the selected pad and its place in the bank at the top right of every page. Seen on the Live III (2026-12-24). Until 0.6.2, a tapped video also went on every other pad you hit within 4 seconds, and reset its start and stop.
- Version 0.6.3 stops that, and adds Undo. Both seen working on the Live III (2026-12-24).
- Version 0.6.4 shows the selected pad's video on VIDEOS, where a tap changes it, and moving Start or Stop shows that picture even while videos play. Seen working on the Live III (2026-12-24).
- Version 0.6.5 adds a luma key, with a range from black to white. Seen working on the Live III (2026-12-24).
- Version 0.6.6 adds play buttons for previewing pads. Seen working on the Live III (2026-12-24).
- Version 0.6.7 adds hue, a loop count and Bounce. Seen working on the XL (2026-12-24).
- From version 0.6.8, hitting a looping pad again starts it over instead of stopping it. Seen working on the XL (2026-12-24).
- Version 0.7.0 adds **Download from YouTube**, for YouTube links. It opens on the Live III, and its code can be scanned from a picture of the real screen (2026-12-24). A download has only been tried on a Mac so far.
- Version 0.8.0 plays the clip's own sound through the plugin's track, with a level for the pad and one over all of them on a new SOUND page. Seen working on the XL (2026-12-29): a pad's tone read -8.71 dB on the MPC's own mixer, and -INF with either level off.
- Version 0.8.1 adds **Semi** and **Fine** on SOUND, which tune the sound and speed the video up and down with it; they are the Speed setting in a sampler's units, and the two stay in step.
- Version 0.8.2 fixes two pads struck at the same tick in a sequence: only one of them used to play, whatever their layers said. It also lets the wheel move the selected pad from any page. Seen working on the XL (2026-12-29): Semi +12 read Speed 200%, Speed 25% read Semi -24, a 4 s tone played in about half the time an octave up, and a pad stepped one semitone while it played carried on from where it was instead of starting over.
- Version 0.8.3 stops the sound ring running short: a session on the Live III reported it short 8 times in 8525 hits, because only 12 ms of sound was kept ready and a paint or a read from the drive can take longer than that. It now keeps 120 ms, and writes a new hit over the part still to be played rather than behind all of it, so hits are heard as quickly as before -- 11 ms in the tests, against 121 ms for the same depth without that.
- Version 0.8.4 gives **Backwards** and **Bounce** their sound, which was silent until now: the ready copy holds plain samples, so a clip runs either way without anything being decoded backwards.
- Versions 0.8.5 to 0.8.7 make the selected pad at the top right work as it was meant to: its name and grid now sit inside the part that takes the wheel, which is what the MPC gives the focus to, and that part draws a ring round itself while it holds the wheel so you can see where the wheel is pointed. The wheel steps a pad at a time over empty pads as well, so you can wheel to an empty one and give it a video. Seen working on the Live III (2026-12-31).
- From version 0.8.8 a pad starts with **Behind** on the MPC's own screen rather than black.
- Version 0.8.9 adds an **All stop** pad, so every video can be stopped from a pad or a sequence instead of the transport, and lets you send the preview to any corner of the screen by tapping that corner of its window. It also puts a dice at the top right of PLAY and of LOOK, which rolls every setting on that page for the selected pad.
- Version 0.9.0 adds **Loop length** on PLAY: one time round can be a piece at the end of the trim rather than all of it, so a loop can start later than the clip does. The four settings pages lost ten pixels a row to make space for it.
- Version 0.9.1 fixes **Bounce** with a loop length, which used to bounce the whole trim before the piece ever came round, and takes the phone's download code off the MPC's screen once a phone has the page, or after 90 seconds if none does.
- Version 0.9.2 does the same for **Backwards**: the loop is now the piece at the end of what you see, so it carries on from where the first time through left off instead of jumping to the other end of the clip.
