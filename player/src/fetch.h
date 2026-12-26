/* Download from YouTube: starts mpctube-get, passes on what it says, and draws the code a phone scans. See fetch.c. */
#pragma once
#include "display.h"
#include "tube_link.h"

int fetch_open(struct tube_link *l, const char *content, const char *home); /* home: the MPC Tube folder on the drive */
void fetch_tap(void);                             /* the button on the page: open, or close again */
void fetch_folder(const char *path);              /* the folder in use. "": none */
void fetch_playing(int yes);                      /* downloads slow down while videos play */
unsigned fetch_code(void);                        /* 0: no code to show. It's another number for each new code */
void fetch_paint(const struct surface *s, int w, int h, int turn); /* the code, as a whole picture. It's shown in the preview's place */
