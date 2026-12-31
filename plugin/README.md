# The MPC Tube plugin

An instrument for the MPC. Put it on a plugin track, hit a pad, and a video covers the screen, with its own sound.

**Status, 2026-12-23:** version 0.1, with four built-in scenes, runs on an MPC XL. Version 0.2.0 adds your own videos and is installed on an MPC Live III. Version 0.2.1 adds the corner preview and the new page layout, and runs there too. Version 0.2.2 shows the built-in scenes before the first hit, and plays real screen recordings there. Version 0.3.0 adds settings for each pad. It runs on the Live III, except that STOP with nothing running didn't clear the video. Version 0.3.1 fixed that, and works there. Version 0.3.3 lines the pad page up with a drum program's pads, and runs there too. Version 0.4.0 adds layers, mute groups and a chroma key. It runs on the Live III. Version 0.4.2 draws enlarged, keyed and layered videos 2 to 3 times faster on the Live III, where all 74 fast cuts in a test session were within 36 ms. Version 0.5.0 puts up to four videos on a pad. It passes its tests on a Mac, and is loaded on the Live III. Version 0.5.1 also remembers which video the next one goes in as. Adding a second video was hard to find there: the Video 2 button on PLAY did nothing until the pad had one. Version 0.5.2 replaces that with **Replace** and **Add** on VIDEOS and a list of the pad's videos on every pad page, and each page only shows the buttons that do something. Version 0.5.3 shows a LOADING picture when you hit a pad whose video isn't ready yet. Both run on the Live III (2026-12-24), where adding, cycling and removing videos and the LOADING picture were all seen working. Version 0.6.0 goes back to one video on a pad, because several were confusing to use, and the pages are simpler for it. The wheel and its push now work the list on VIDEOS. It runs on the Live III (2026-12-24), where turning the wheel and picking a video with its push both work. It is on the XL too. Version 0.6.1 lets you select an empty pad, and Paste puts the video there as well as its settings. Seen working on the Live III (2026-12-24), and it runs on the XL. Version 0.6.2 shows the selected pad and its place in the bank at the top right of every page. Seen on the Live III (2026-12-24). Until 0.6.2, a tapped video also went on every other pad you hit within 4 seconds, and reset its start and stop. Version 0.6.3 stops that, and adds Undo. Both seen working on the Live III (2026-12-24). Version 0.6.4 shows the selected pad's video on VIDEOS, where a tap changes it, and moving Start or Stop shows that picture even while videos play. Seen working on the Live III (2026-12-24). Version 0.6.5 adds a luma key, with a range from black to white. Seen working on the Live III (2026-12-24). Version 0.6.6 adds play buttons for previewing pads. Seen working on the Live III (2026-12-24). Version 0.6.7 adds hue, a loop count and Bounce. Seen working on the XL (2026-12-24). From version 0.6.8, hitting a looping pad again starts it over instead of stopping it. Seen working on the XL (2026-12-24). Version 0.7.0 adds **Download from YouTube**, for YouTube links. It opens on the Live III, and its code can be scanned from a picture of the real screen (2026-12-24). A download has only been tried on a Mac so far. Version 0.8.0 plays the clip's own sound through the plugin's track, with a level for the pad and one over all of them on a new SOUND page. Seen working on the XL (2026-12-29): a pad's tone read -8.71 dB on the MPC's own mixer, and -INF with either level off. Version 0.8.1 adds **Semi** and **Fine** on SOUND, which tune the sound and speed the video up and down with it; they are the Speed setting in a sampler's units, and the two stay in step. Version 0.8.2 fixes two pads struck at the same tick in a sequence: only one of them used to play, whatever their layers said. It also lets the wheel move the selected pad from any page. Seen working on the XL (2026-12-29): Semi +12 read Speed 200%, Speed 25% read Semi -24, a 4 s tone played in about half the time an octave up, and a pad stepped one semitone while it played carried on from where it was instead of starting over. Version 0.8.3 stops the sound ring running short: a session on the Live III reported it short 8 times in 8525 hits, because only 12 ms of sound was kept ready and a paint or a read from the drive can take longer than that. It now keeps 120 ms, and writes a new hit over the part still to be played rather than behind all of it, so hits are heard as quickly as before -- 11 ms in the tests, against 121 ms for the same depth without that. Version 0.8.4 gives **Backwards** and **Bounce** their sound, which was silent until now: the ready copy holds plain samples, so a clip runs either way without anything being decoded backwards. Versions 0.8.5 to 0.8.7 make the selected pad at the top right work as it was meant to: its name and grid now sit inside the part that takes the wheel, which is what the MPC gives the focus to, and that part draws a ring round itself while it holds the wheel so you can see where the wheel is pointed. The wheel steps a pad at a time over empty pads as well, so you can wheel to an empty one and give it a video. Seen working on the Live III (2026-12-31). From version 0.8.8 a pad starts with **Behind** on the MPC's own screen rather than black. Version 0.8.9 adds an **All stop** pad, so every video can be stopped from a pad or a sequence instead of the transport, and lets you send the preview to any corner of the screen by tapping that corner of its window. It also puts a dice at the top right of PLAY and of LOOK, which rolls every setting on that page for the selected pad. Version 0.9.0 adds **Loop length** on PLAY: one time round can be a piece at the end of the trim rather than all of it, so a loop can start later than the clip does. The four settings pages lost ten pixels a row to make space for it. Version 0.9.1 fixes **Bounce** with a loop length, which used to bounce the whole trim before the piece ever came round, and takes the phone's download code off the MPC's screen once a phone has the page, or after 90 seconds if none does. Version 0.9.2 does the same for **Backwards**: the loop is now the piece at the end of what you see, so it carries on from where the first time through left off instead of jumping to the other end of the clip.

## Playing it

**Straight away:** the PADS page offers four built-in scenes: Night Drive, Mirror Ball, Levels and Tunnel. Hit any four pads and each takes the next one. To choose, tap a scene first, then hit its pad. The scenes step aside once you choose a folder. The first time ever, they take a few seconds to prepare.

**Your own videos:**

1. On the VIDEOS page, tap **Change folder**. Tap a drive, then folders, then **Use this folder**. **Up one folder** is at the top of the list. In a long list, drag the slider.
2. Hit a pad to select it, then tap a video. That puts the video on the pad, or changes the one it has. The list shows a pink ring around the selected pad's video, and scrolls to it. If you change a pad back to a video it had before, its start and stop come back too, for as long as Undo remembers them.
3. With no pad selected, a tapped video waits for a pad. Hit more empty pads to put it there too. It replaces the video on one pad at most: the first pad you hit. It lets go 4 seconds after the last pad, or after 20 seconds without one. To let go of a selected pad, tap it on the PADS page.
4. Once a pad's copy is ready, hit the pad to play it.

Scroll a long list by dragging it, or with the slider.

**From YouTube:**

1. On the VIDEOS page, choose a folder, then tap **Download from YouTube**. A code shows in the preview window.
2. Scan it with a phone on the same Wi-Fi, or type the address next to it into any browser. Paste a link to a video, and tap **Get it**.
3. The page on the MPC shows how far it is, and says when the video is saved. It's in the list then, like any other.

- It gets the picture up to 1080p, and the sound with it. YouTube has no file with both in it above 360 lines any more, so it fetches them one after the other and keeps the sound in a hidden file beside the video. Nothing lists that file, and a video whose sound won't come is still saved and plays silent. Videos can be 15 minutes long at most. Playlists, live streams and videos that need a sign-in don't work.
- Up to eight links can wait in line. Each video goes in the folder that was open when you sent its link.
- **Done** closes the phone page, and it closes by itself after 10 minutes without a new link. Downloads on their way still finish. Loading another project stops them.
- The code is part of that view of the page. Tap **Change folder** and it comes off the screen until you're back, so it isn't left over the MPC's own screen while you look elsewhere. The downloads carry on, and the phone page stays open.
- **The code doesn't stay up.** It goes as soon as your phone has the page, because that is all it was for, and after 90 seconds if no phone comes -- nothing can tell the plugin you switched to another tab, so it gives up rather than sit over the MPC's screen. The phone page stays open either way, so your phone and the address next to the code go on working. Tap **Done** and **Download from YouTube** again for a new code.
- A video on a pad takes the code's place while it plays. Downloads slow down meanwhile.
- **When downloads stop working**, tap **Update yt-dlp** on the phone page. YouTube changes often, and [yt-dlp](https://github.com/yt-dlp/yt-dlp), the program that does the downloading, follows. It only updates when you ask.
- YouTube only allows downloads with permission. Use your own videos, or ones you're cleared to use.

**With the wheel:** touch the VIDEOS page once after loading a project, so the MPC gives it the wheel. The MPC remembers that when you come back from another page. Turning moves a pointer through the list, and a push does what a tap does: it opens a folder, or picks a video for your pads. Above the top of the list the pointer moves on to the buttons, so a long turn up always ends on **Change folder** or **Use this folder**. **Download from YouTube** is just below **Change folder**. A folder with only videos in it opens with the pointer on **Use this folder** already.

It plays MP4, MOV and M4V files with H.264, HEVC, ProRes or MPEG-4 video. Subfolders aren't searched.

- **The first time a video goes on a pad**, MPC Tube makes its own copy, and the pad on the PADS page says **Loading** with a percentage, or **Waiting** if another is being made first. Hit the pad meanwhile and the screen shows a LOADING picture with the same percentage for a moment and a half, then gives the MPC's screen back. It only shows while no video is playing, so it never covers one. On the Live III, screen recordings of about 70 seconds took about 30 seconds each (**Seen**, 2026-12-23). A 30-second clip in 4K HEVC should take about two and a half minutes. Copying pauses while a video plays.
- **PADS** shows the MPC's drum pads, one bank at a time. A01 is at the bottom left and starts at C1, like a drum program. The arrows go through banks A to H, and hitting a pad turns to its bank. Hit or tap a pad to select it, empty ones too. **Clear** empties it. **Clear all** needs a second tap.
- **All stop on a pad:** select an empty pad on PADS and tap **All stop**. Hitting that pad then gives the MPC's screen back, exactly as STOP does, from your fingers or from a sequence. It holds no video: a tapped video goes to the next pad instead, and Paste leaves it alone, so you can't lose it mid-show. The button is lit while the selected pad is one; tap it again, or tap **Clear**, to make the pad empty.
- **Preview a pad without hitting it:** tap the small play button on it, or the preview window at the bottom left of any page for the selected pad. It plays in that window, whatever **Video** is set to, with the pad's own settings. Tap the window to stop it. A hit or STOP ends it too. While a sequence is playing videos, previews wait until you stop it.
- **If the page keeps jumping to the same pad**, something is sending that note. A stuck key on a connected keyboard does it.
- **Undo**, on the PADS page, puts pads back as they were before you put a video on them, or before Paste, Reset, Clear or Clear all, with their start and stop. Tap it again to go back further, up to 256 pads. It doesn't undo sliders and buttons on PLAY, LOOK and LAYER, apart from the dice on PLAY and LOOK, which it does take back a roll at a time. It starts empty when you load a project.
- You can also tap an empty pad on the screen to put the chosen video on it.
- While a sequence runs, its notes don't change which pad is selected. Tap the page to select one.
- **If the wrong pad plays:** tap **Set A1**, then hit your pad A1 within 30 seconds, on any track that plays MPC Tube. The page stays as it is, and its notes move to match your pads. The project remembers it.
- **From a drum program**, everything lines up as it is. The plugin track's own pads usually start an octave higher, because Pad Perform starts at octave 2. Set it to Chromatic, octave 1, and both match.
- **Video**, on the PADS page, has three settings. **Full** covers the screen. **Preview** plays in a corner, so you can keep using the MPC. **Off** shows nothing. None of them change your pads.
- **Which corner the preview plays in:** tap that corner of the preview's window, on any page. The four corners of the window are buttons, and the lit one is where it plays; the middle of the window still starts and stops a preview. It starts at the lower left, which is where the window itself is drawn, and the phone's download code moves with it. The other three corners cover part of our own page while a video plays there, which is the point: pick the one that leaves the MPC's screen, or your own page, clear.
- **Get the MPC's screen back:** press STOP, whether the sequence is running or not, or hit a pad set to **All stop**.
- While a sequence is running, a tapped video still changes the selected pad. With none selected, hits only put it on empty pads.

**A pad has one video.** Put another on it and that one takes its place, with the same settings but its own start and stop. Projects from version 0.5, where a pad could have four, open with the first video on each pad. Saving the project then leaves the others out.

**Each pad's settings.** Hit a pad, then open PLAY, LOOK, LAYER or SOUND. The top right of every page says which pad is selected, and the small grid there shows where it is in its bank. Touch that and turn the wheel to move to another pad without going back to PADS: it steps between the pads that have something on them, and the page follows to the new pad's bank. The card at the top left has its video, and how long that is. Changes show in the bottom left corner for a moment, or straight away if the video is playing. **Start**, **Stop** and **Loop length** always show their own picture. Videos that were playing come back a moment later, and the pad you're changing starts over. While a sequence runs, nothing stops: the videos play on with the new settings. You can set Start and Stop while a video is still loading, but without the picture. The first Q-Links on each page follow its sliders.

| PLAY | |
|---|---|
| One shot | Plays to the end, then gives the screen back |
| Loop | Goes round until you press STOP, or as many times as **Loops** says. Hitting the pad again starts it over |
| Freeze | Keeps the last picture up until you press STOP or hit the pad again |
| While held | Goes round until you let go |
| Start, Stop | − and + move one picture at a time |
| Speed | 25 to 400%. The same setting as **Semi** and **Fine** on SOUND, in percent |
| Direction | **Forward**, **Backwards**, or **Bounce**: there and back. Works with all four ways to play |
| Loops | Only there for Loop. 1 to 99 times, then the screen comes back, or **Endless**. With Bounce, there and back is one time |
| Loop length | Only there for Loop. How much of the trim one time round plays, counted back from **Stop**, so a shorter one starts the loop later: with the trim from 2 to 5 seconds, a loop length of 2 seconds goes round from 3 to 5. The first time through always plays the whole trim, and the picture it shows while you move it is where the loop starts. − and + move one picture. The piece is always at the end of what you see: with **Backwards** that is the pictures nearest the start, and with **Bounce** it plays forwards to the stop and then goes there and back over the piece. **While held** goes round it too |
| Dice | At the top right: rolls every setting on this page at once, for the selected pad. Speed stays within an octave either way, Start and Stop keep at least half of what is left of the clip, and Loop length is often all of the trim and otherwise half of it or more, so a roll is always something you can watch. **Undo** on PADS takes a roll back |

| LOOK | |
|---|---|
| Fit | Shows the whole picture, with black around it, instead of filling the screen |
| Mirror, Flip, Invert | Left to right, upside down, negative |
| Color | 0% is black and white, 200% is strong |
| Hue | Turns every color, After Dark's too. The middle is as filmed, up goes from red to yellow to green |
| After Dark | Fades to our plum, pink and champagne colors |
| Zoom, Position | Zoom in, then drag the dot to choose which part you see |
| Dice | The same for this page. Mirror and Flip are coin flips, Invert comes up about one roll in four, and Zoom goes up to 250%. **Undo** on PADS takes a roll back |

| LAYER | |
|---|---|
| Layer | 1 to 9, the higher one is on top. **Auto** counts as 5. In the same layer, the newest is on top |
| Mute group | Pads in the same group cut each other off, so they never overlap |
| Key | Makes one color see-through: green, blue, black or white. **Luma** goes by brightness instead |
| Darkest, Brightest | With Luma: only what's between them stays. Move Darkest up to lose the dark parts, or Brightest down to lose the bright ones. With Darkest above Brightest, what's between them goes instead |
| Amount, Soft edge | How much around that color goes too, and how gently it fades |
| Behind | What shows where nothing covers the screen: the MPC's own screen to start with, or black, white or pink |

| SOUND | |
|---|---|
| This pad | How loud this pad's video is, or **Off**. A pad that is Off costs nothing: its sound is never read |
| All pads | The same over every pad at once, so one movement takes the sound down. Also on a Q-Link on every page |
| Semi, Fine | Tunes the sound, by semitones and by cents. The video speeds up and slows down with it, the way a sampler does. This is **Speed** in another unit: ±24 semitones is exactly its 25% to 400%, and moving either one moves the other |

**The sound.** A video that has sound in it plays it, through the plugin's own track, so the MPC's mixer gives you level, inserts, sends, routing and recording with nothing more to set up. Both levels start all the way up. **Backwards** and **Bounce** play their sound too, reversed and bouncing with the picture; a bounce turns a frame short of its Stop point, which is a thirty-third of a second nobody can hear. **Speed** moves the pitch with it, the way a sampler does, and **Semi** and **Fine** on SOUND are the same setting said in semitones and cents, which is the way you would tune a sample. Tuning while a pad plays does not restart it: the sound carries on from where it is, at the new pitch. A video with no sound in it is silent, and so is every pad in a project saved before version 0.8, where downloads had no sound at all.

Once a pad is sounding, its pictures follow the sound rather than the clock, so the two cannot drift apart over a long clip.

**Two videos can play at once.** A third replaces the oldest. When the top one ends or stops, the one below is still running. A full-screen video hides whatever is below it, so use a key, or **Fit** with a video of another shape, to see both. If there's no video below, you see what **Behind** says.

**Copy a pad:** on the PADS page, select it and tap **Copy**, then select another pad and tap **Paste**. An All stop pad is left out of all of this: Copy, Paste and Reset want a video. An empty pad gets the video and all its settings. A pad that has a video keeps it and only takes the settings, with start and stop only if it's the same video. To replace the video too, tap **Clear** and then **Paste**. **Reset** puts a pad's settings back, and needs a second tap.

Notes can come from pads, a recorded clip, another track or external gear, as with any instrument. The folder and the pads are saved with the project. If a file has moved, its pad says "File not found" and the others keep working. MPC Tube also looks for it by name in the folder you're using.

**Where the copies go:** `MPC Tube/Ready` on the internal drive, or on the drive the plugin is on if there's no internal one. Your own files are never changed. When the copies pass 20 GB, or the drive has less than 2 GB left, the ones used longest ago are deleted. You can delete the folder yourself at any time: copies are made again when they're needed.

## Build and test

```sh
plugin/build.sh            # makes "plugin/build/Slow Ops - VST - MPC Tube". Installs nothing
plugin/tests/check.sh      # our tests, the SDK's simulated MPC, its validator and its page preview, side by side, about a minute
```

It needs Akai's plugin SDK next to this project as `../mpc-chess` (or set `MPC_SDK`), and the [Neon Night](../clips/neon-night) and [loading](../clips/loading) clips.

**Seeing it on a real MPC.** A screenshot from the MPC app leaves the video out. `player/look.sh picture.png` saves what the screen really shows, video included. It only looks at the display. See the [player](../player/README.md). To redraw the pages after changing `ui/page.html`, `ui/layout.json` or the theme, run `plugin/build.sh --art` (needs Chrome and puppeteer-core).

## How it works

- `src/MPCTube.cpp` holds the pads and saves them. Its audio code only writes to shared memory.
- `src/StageLink.h` starts the video program from `Content/`, restarts it if it crashes (three tries), and stops it when the plugin is removed. If the MPC app itself dies, the video program notices and leaves too.
- `../player/src/get.c` is the downloader, a small program of its own. It serves the phone page (`get.html`) and runs yt-dlp. The video program starts it when you tap **Download from YouTube** (`fetch.c`), and draws the code. See [architecture](../docs/architecture.md#download-from-youtube) for how it's kept safe.
- `src/tube_link.h` is the shared memory they talk through. `src/look.h` is how one pad's video looks.
- `../player/src/stage.c` is the video program. `library.c` handles folders and copies, `ready.c` makes a copy, `voice.c` unpacks pictures in time and `mixer.c` draws them. The LOADING picture is a built-in clip of 101 pictures, one for each percent: a hit on a pad that isn't ready shows the one for its copy's progress. On the MPC it adds to a short log in `/tmp/mpc-tube.log`, one part per session. Make an empty file `/tmp/mpc-tube-listen` and load the project again, and the log also shows every MIDI message the plugin gets.

**Ready copies.** Ordinary videos only store a full picture now and then, so starting in the middle or playing backwards means decoding everything in between. A copy has only full pictures, already the right size and turned for that MPC's screen.

**The fast cut.** Switching the screen to a new picture means waiting for a refresh, or two when the MPC is drawing as well. So when a video is already up, the first picture of the new one is painted straight over the one on screen. That can tear for one refresh. One drawing fills both the picture on screen and the next one. A solid picture can be painted into a see-through buffer, but a see-through one can't go into a solid buffer, so that change waits for a normal switch.

## Test results

**Version 0.5.3, on the MPC Live III, 2026-12-24,** real screen in Preview, screen recordings of 45 to 70 seconds, some keyed over the MPC's screen. Pads were pressed from a computer (`mpcctl press`) and the screen was checked with `player/look.sh`: 36 hits, 2,436 frames, none dropped. With a video already up, a cut took 11.4 ms on average and 31.1 ms at worst (31 hits). Over the MPC's screen it took 11.5 ms on average and 17.5 ms at worst (5 hits). Drawing one video took 2.4 ms on average, two at once 6.4 ms.

**Version 0.2, on the MPC Live III with a pretend screen, 2026-12-23:** 28 hits, 138 frames, none dropped. The very first hit on a brand-new pad took 35 to 41 ms, because its pictures weren't unpacked yet. Every other cut took 25 ms or less.

**Version 0.1, on the MPC XL, 2026-12-23,** playing the built-in scenes in one session of about six hours, most of it idle:

| | |
|---|---|
| Hits | 527. 511 reached the screen, and 16 were replaced by a newer note first |
| Note to picture, video already up | 9.8 ms on average, 95% within 17.3 ms, 18.4 ms at worst (489 hits) |
| Note to picture, over the MPC's screen | 10.7 ms on average, 95% within 18.1 ms, 30.7 ms at worst (22 hits) |
| Frames | 4,061 shown, 4 dropped |
| Loading the clip | 1.4 s |
| Waiting for a note, no video up | About 4% of one small core |
| Closing | The video program left, and the MPC app kept running without a restart |

Times start when the plugin gets the note, so they leave out the time from finger to plugin. With a video already up, the end point is worked out from the screen's refresh, not filmed.

## Limits of this version

- Two videos at once, at most.
- One MPC Tube at a time. A second one says "Already on another track" and takes over when the first is removed.
- Only 64-bit MPCs, and only the XL and Live III have been tried. On 32-bit models the page says it needs a 64-bit MPC.
- iPhone HDR videos may look a bit flat.
- How hard you hit makes no difference.
- The plugin takes 55 MB, of which yt-dlp is 41 MB. Downloading adds about 100 MB of memory while it runs (**Bet**).
