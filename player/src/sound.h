/* Where a downloaded video's sound is kept.
 *
 * YouTube has no file with both the picture and the sound in it above 360 lines any more (checked 2026-12-30: the only
 * one left is itag 18, 640 x 360). Taking that would throw away three quarters of the picture on a 1280 x 800 screen,
 * so mpctube-get fetches the best picture and the best sound as two files, and ready_make() puts them together when it
 * makes the copy that gets played.
 *
 * The sound goes beside the video under a hidden name: "/a/b/Clip.mp4" keeps its sound in "/a/b/.Clip.mp4.m4a".
 * Nothing lists it, because library.c skips names that start with a dot and only shows .mp4, .mov and .m4v. Two
 * programs have to agree on that name, so the rule lives here and nowhere else.
 *
 * A video with no file beside it simply has no sound, which is what every video downloaded before this did. */
#pragma once
#include <stdio.h>
#include <string.h>

/* Writes the sound's path for `video`. 0, or -1 if it doesn't fit. */
static inline int sound_beside(const char *video, char *to, size_t size) {
    const char *slash = strrchr(video, '/');
    const size_t dir = slash ? (size_t)(slash - video) + 1 : 0;
    const int n = snprintf(to, size, "%.*s.%s.m4a", (int)dir, video, video + dir);
    return n < 0 || (size_t)n >= size ? -1 : 0;
}
