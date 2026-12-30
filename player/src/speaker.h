/* The sound of the playing pads, kept ready for the plugin. See speaker.c. */
#pragma once
#include "library.h"
#include "voice.h"

/* Starts the thread. 0, or -1 with a message on stderr, and then everything stays silent. */
int speaker_open(struct tube_link *link);
void speaker_close(void);

/* What is sounding now. Called by the main loop whenever a voice starts, stops or has its settings changed, with the
 * voices it keeps (either may be idle). It takes its own handle on each copy, so the caller may let go straight after. */
void speaker_voices(const struct voice *a, const struct voice *b);

/* How many of the plugin's blocks found the ring short, for the log. */
unsigned speaker_starved(void);
