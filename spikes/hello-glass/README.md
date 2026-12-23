# hello-glass

Shows one still picture on a spare display layer of a running MPC for a few seconds, then removes it. Nothing is installed and the MPC app isn't restarted.

**Result, MPC XL, 2026-12-22: it works.** The picture was active on layer 76 for five seconds, above the MPC's layer 34. Afterwards layer 76 was free, the MPC app was still the same process, its screen matched the grab from before pixel for pixel, and there were no kernel or MPC errors. All seven spare layers reported that they can reach the screen and take plain RGB pictures.

Not tested: moving video, audio dropouts, pad timing, playing while it runs, or the Live III.

## Run it again

Save the project and stop playback first.

```sh
# Build, with zig 0.17 (../mpc-chess/.sdk-tools has a copy)
zig cc -target aarch64-linux-musl -static -O2 -s -o hello hello.c

# Turn a 1280x800 picture the way the MPC draws its screen: 90 degrees clockwise
ffmpeg -i pic.png -vf transpose=1 -f rawvideo -pix_fmt bgr0 pic.raw

# Copy hello to /tmp on the MPC, then feed it the picture. PID is the "MPC 3 Main" process
ssh root@mpc-xl.local '/tmp/hello show PID 5' < pic.raw
```

Run `show` in the foreground: a shell's background job loses the picture input.
