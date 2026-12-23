#define _GNU_SOURCE
#include "midi.h"
#include <errno.h>
#include <fcntl.h>
#include <sound/asequencer.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int fail(const char *what) { fprintf(stderr, "MIDI %s: %s\n", what, strerror(errno)); return -1; }

static int seq_open(const char *name, int *id) {
    int fd = open("/dev/snd/seq", O_RDWR | O_CLOEXEC);
    if (fd < 0) return fail("open");
    struct snd_seq_client_info ci = {0};
    if (ioctl(fd, SNDRV_SEQ_IOCTL_CLIENT_ID, id)) { fail("client id"); close(fd); return -1; }
    ci.client = *id;
    if (ioctl(fd, SNDRV_SEQ_IOCTL_GET_CLIENT_INFO, &ci)) { fail("client info"); close(fd); return -1; }
    snprintf(ci.name, sizeof ci.name, "%s", name);
    if (ioctl(fd, SNDRV_SEQ_IOCTL_SET_CLIENT_INFO, &ci)) { fail("client name"); close(fd); return -1; }
    return fd;
}

int midi_open(const char *client, const char *port) {
    int id, fd = seq_open(client, &id);
    if (fd < 0) return -1;
    struct snd_seq_port_info pi = {.addr = {.client = id}};
    snprintf(pi.name, sizeof pi.name, "%s", port);
    pi.capability = SNDRV_SEQ_PORT_CAP_WRITE | SNDRV_SEQ_PORT_CAP_SUBS_WRITE;
    pi.type = SNDRV_SEQ_PORT_TYPE_MIDI_GENERIC | SNDRV_SEQ_PORT_TYPE_APPLICATION;
    pi.midi_channels = 16;
    if (ioctl(fd, SNDRV_SEQ_IOCTL_CREATE_PORT, &pi)) { fail("port"); close(fd); return -1; }
    return fd;
}

int midi_next(int fd, struct midi_note *n) {
    struct snd_seq_event e;
    ssize_t r = read(fd, &e, sizeof e);
    if (r < 0) return errno == EINTR || errno == ENOSPC ? 0 : fail("read"); /* ENOSPC: events were lost, carry on */
    if (r != sizeof e) return -1;
    if (e.type != SNDRV_SEQ_EVENT_NOTEON || !e.data.note.velocity) return 0;
    *n = (struct midi_note){e.data.note.note & 127, e.data.note.velocity, e.data.note.channel & 15};
    return 1;
}

int midi_tap(const char *client, int note, int velocity) {
    static int fd = -1, dest = -1, id;
    if (fd < 0) {
        if ((fd = seq_open("MPC Tube tapper", &id)) < 0) return -1;
        struct snd_seq_client_info ci = {.client = -1};
        while (!ioctl(fd, SNDRV_SEQ_IOCTL_QUERY_NEXT_CLIENT, &ci)) if (!strcmp(ci.name, client)) { dest = ci.client; break; }
        if (dest < 0) { fprintf(stderr, "no MIDI client called %s\n", client); return -1; }
    }
    struct snd_seq_event e = {.type = SNDRV_SEQ_EVENT_NOTEON, .queue = SNDRV_SEQ_QUEUE_DIRECT, .source = {.client = id}, .dest = {.client = dest, .port = 0}};
    e.data.note.note = note;
    e.data.note.velocity = velocity;
    return write(fd, &e, sizeof e) == sizeof e ? 0 : fail("tap");
}
