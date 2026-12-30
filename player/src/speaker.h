/* The sound of the playing pads, kept ready for the plugin. See speaker.c. */
#pragma once
#include "library.h"
#include "voice.h"

/* Starts the thread. 0, or -1 with a message on stderr, and then everything stays silent. */
int speaker_open(struct tube_link *link);
void speaker_close(void);

/* What is sounding now. Called by the main loop whenever a voice starts, stops or has its settings changed, with the
 * voices it keeps (either may be idle). It takes its own handle on each copy, so the caller may let go straight after. */
void speaker_voices(const struct voice *a, const struct voice *b, double at);   /* at: the clock voice_at is given */

/* How long this voice's clip has been running, in ms at the speed it has now, counted from the sound the MPC has played
 * rather than from the clock. 1 and *ms, or 0 if it has no sound or the plugin is not playing the ring. Negative ms
 * means its sound is in the ring but has not been reached yet. A voice tuned or trimmed while it played keeps its
 * place, so this does not go back to nothing when its settings change. */
int speaker_elapsed(uint32_t serial, double *ms);

/* How many of the plugin's blocks found the ring short, for the log. */
unsigned speaker_starved(void);
