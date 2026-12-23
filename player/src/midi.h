/* A MIDI input that MPC tracks can send to. Talks to the kernel's ALSA sequencer directly, so nothing to link. */
#pragma once

struct midi_note { int note, velocity, channel; }; /* channel 0-15 */

int midi_open(const char *client, const char *port);  /* file descriptor, or -1 with a message on stderr */
int midi_next(int fd, struct midi_note *n);           /* waits; 1 = a note was hit, 0 = something else, -1 = closed or error */
int midi_tap(const char *client, int note, int velocity); /* for rehearsals: send a hit to the named client's first port */
