/**
 * @file midi.cpp
 * @brief Standard MIDI File export (SMF type 1, one track per OPNA part).
 */
#include "midi.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <esp_log.h>

#include "studio.h"

#define PPQ 480
#define TICK16 120
#define EXPORT_TRACKS 10

static const char *const k_track_name[EXPORT_TRACKS] = {
  "FM1", "FM2", "FM3", "FM4", "FM5", "FM6",
  "SSG1", "SSG2", "SSG3", "DRM",
};

static void put32(FILE *f, uint32_t v) {
  fputc((v >> 24) & 255, f); fputc((v >> 16) & 255, f);
  fputc((v >> 8) & 255, f); fputc(v & 255, f);
}
static void put16(FILE *f, uint16_t v) {
  fputc((v >> 8) & 255, f); fputc(v & 255, f);
}
static void putvar(FILE *f, uint32_t v) {
  uint8_t b[4];
  int n = 0;
  b[n++] = v & 0x7f;
  while ((v >>= 7) != 0) b[n++] = (v & 0x7f) | 0x80;
  while (n--) fputc(b[n], f);
}

static long begin_track(FILE *f) {
  fwrite("MTrk", 1, 4, f);
  long lenpos = ftell(f);
  put32(f, 0);
  return lenpos;
}

static void finish_track(FILE *f, long lenpos, uint32_t last, uint32_t total) {
  putvar(f, total > last ? total - last : 0);
  fputc(0xff, f); fputc(0x2f, f); fputc(0, f);
  long end = ftell(f);
  uint32_t len = (uint32_t)(end - lenpos - 4);
  fseek(f, lenpos, SEEK_SET);
  put32(f, len);
  fseek(f, 0, SEEK_END);
}

static int channel_of(int t) {
  return t < 6 ? t : (t < 9 ? t : 9);
}

static uint8_t drum_note(int note) {
  static const uint8_t n[6] = {36, 38, 39, 42, 45, 47};
  return n[note >= 0 && note <= 5 ? note : 0];
}

int midi_export(const char *path) {
  const struct st_song *song = studio_song();
  int pages = studio_pattern_limit();
  int bpm = studio_bpm();
  if (bpm < 1) bpm = 1;

  FILE *f = fopen(path, "wb");
  if (!f) {
    ESP_LOGE("midi", "open %s failed", path);
    return -1;
  }

  /* type 1: tempo track + 10 part tracks */
  fwrite("MThd", 1, 4, f);
  put32(f, 6); put16(f, 1); put16(f, EXPORT_TRACKS + 1); put16(f, PPQ);

  long lp = begin_track(f);
  putvar(f, 0); fputc(0xff, f); fputc(0x51, f); fputc(3, f);
  uint32_t usec = 60000000u / (uint32_t)bpm;
  fputc((usec >> 16) & 255, f); fputc((usec >> 8) & 255, f); fputc(usec & 255, f);
  finish_track(f, lp, 0, 0);

  uint32_t total = 0;
  for (int p = 0; p < pages; p++)
    total += (uint32_t)studio_pattern_length(p) * TICK16;

  int notes = 0;
  for (int ch = 0; ch < EXPORT_TRACKS; ch++) {
    lp = begin_track(f);
    putvar(f, 0); fputc(0xff, f); fputc(0x03, f);
    size_t nlen = strlen(k_track_name[ch]);
    putvar(f, (uint32_t)nlen);
    fwrite(k_track_name[ch], 1, nlen, f);

    uint32_t last = 0;
    uint32_t at = 0;
    for (int p = 0; p < pages; p++) {
      int len = studio_pattern_length(p);
      for (int s = 0; s < len; s++) {
        uint32_t base = at + (uint32_t)s * TICK16;
        for (int t = 0; t < ST_TRACKS; t++) {
          if (channel_of(t) != ch) continue;
          const struct st_step *st = &song->step[p][t][s];
          if (st->note == 0xff || song->mute[t] || song->level[t] == 0) continue;
          int note = st->note;
          if (t == ST_TRK_DRUM) note = drum_note(note);
          int vel = st->vel * 8;
          if (vel < 1) vel = 1;
          if (vel > 127) vel = 127;
          putvar(f, base - last);
          last = base;
          fputc(0x90 | ch, f); fputc(note, f); fputc(vel, f);
          notes++;

          uint32_t g = (uint32_t)TICK16 * (st->gate + 1) / 16u;
          if (g < 8) g = 8;
          putvar(f, base + g - last);
          last = base + g;
          fputc(0x80 | ch, f); fputc(note, f); fputc(0, f);
        }
      }
      at += (uint32_t)len * TICK16;
    }
    finish_track(f, lp, last, total);
  }

  fclose(f);
  ESP_LOGI("midi", "exported %s: %d notes, %u ticks, type 1/%d tracks",
           path, notes, total, EXPORT_TRACKS + 1);
  return notes > 0 ? 1 : -1;
}
