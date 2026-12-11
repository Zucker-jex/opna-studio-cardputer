#include "midi_synth.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "midi_synth.h"
#include "pfm/opna.h"
#include "patches.h"
#include "notes.h"
#include "studio_guard.h"
#include "studio.h"
#include "pmd_audio.h"

struct MidiEvent { uint8_t status, d1, d2; };

struct MidiVoice {
  uint8_t active;
  uint8_t sustained;
  uint8_t note;
  uint8_t vel;
  uint8_t ch;
  uint8_t patch;
  uint32_t age;
};

struct MidiSynth {
  struct opna opna;
  struct MidiVoice fm[6];
  struct MidiVoice ssg[3];
  uint8_t patch[16];
  uint8_t volume[16];
  uint8_t expression[16];
  uint8_t pan[16];
  int16_t bend[16];
  uint8_t mod[16];
  uint8_t pressure[16];
  uint8_t mod_phase[16];
  uint8_t sustain[16];
  uint32_t age;
  volatile int active;
  volatile int seen;
  uint32_t last_event_us;
  struct MidiMonitor mon;
};

static struct MidiSynth S;
static QueueHandle_t s_q;
static portMUX_TYPE s_mon_mux = portMUX_INITIALIZER_UNLOCKED;
static int drum_index(int note) {
  static const uint8_t map[][2] = {
    {35,0},{36,0},{37,5},{38,1},{39,1},{40,1},
    {41,4},{42,3},{43,4},{44,3},{45,4},{46,3},{47,4},{48,4},
    {49,2},{50,4},{51,2},{52,2},{53,2},{54,3},{55,2},{56,5},
    {57,2},{58,5},{59,2},{60,4},{61,4},{62,4},{63,4},{64,4},
    {65,4},{66,4},{67,5},{68,5},{69,3},{70,3},{71,5},{72,5},
    {73,3},{74,3},{75,5},{76,5},{77,5},{78,4},{79,4},{80,2},
    {81,2},
  };
  for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    if (map[i][0] == note) return map[i][1];
  return -1;
}

static void mon_label(char *out, int ch, int note) {
  static const char *const nn[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
  if (ch == 9) {
    int d = drum_index(note);
    static const char *const dn[6] = {"BD","SD","TP","HH","TM","RM"};
    snprintf(out, 8, "%s", d >= 0 ? dn[d] : "--");
  } else {
    snprintf(out, 8, "%s%d", nn[note % 12], note / 12 - 1);
  }
}

static void mon_on(int ch, int note, int vel) {
  if (ch < 0) return;
  if (ch > 9) ch = 9;
  portENTER_CRITICAL(&s_mon_mux);
  struct MidiMonitorRow *r = &S.mon.row[ch];
  r->active = 1; r->note = (uint8_t)note; r->vel = (uint8_t)vel;
  r->last_us = (uint32_t)esp_timer_get_time();
  mon_label(r->label, ch, note);
  snprintf(S.mon.last, sizeof(S.mon.last), "CH%d %s V%d", ch + 1, r->label, vel);
  S.mon.serial++;
  portEXIT_CRITICAL(&s_mon_mux);
}

static void mon_off(int ch, int note) {
  if (ch < 0 || ch > 9) return;
  portENTER_CRITICAL(&s_mon_mux);
  struct MidiMonitorRow *r = &S.mon.row[ch];
  if (r->active && r->note == (uint8_t)note) r->active = 0;
  S.mon.serial++;
  portEXIT_CRITICAL(&s_mon_mux);
}

static void mon_clear(void) {
  portENTER_CRITICAL(&s_mon_mux);
  memset(S.mon.row, 0, sizeof(S.mon.row));
  S.mon.serial++;
  portEXIT_CRITICAL(&s_mon_mux);
}

static void fm_patch_write(int ch, int patch) {
  const struct st_patch *p = &st_patches[patch % ST_PATCHES];
  unsigned b = ch >= 3 ? 0x100u : 0u, c = (unsigned)ch % 3u;
  for (int s = 0; s < 4; s++) {
    const struct st_op *o = &p->op[s];
    unsigned r = 0x30u + b + c + 4u * (unsigned)s;
    opna_writereg(&S.opna, r, ((unsigned)o->det << 4) | (o->mul & 15));
    opna_writereg(&S.opna, r + 0x10, o->tl & 0x7f);
    opna_writereg(&S.opna, r + 0x20, ((unsigned)o->ks << 6) | (o->ar & 31));
    opna_writereg(&S.opna, r + 0x30, o->dr & 31);
    opna_writereg(&S.opna, r + 0x40, o->sr & 31);
    opna_writereg(&S.opna, r + 0x50, ((unsigned)o->sl << 4) | (o->rr & 15));
  }
  opna_writereg(&S.opna, 0xB0u + b + c, ((unsigned)p->fb << 3) | (p->alg & 7));
  opna_writereg(&S.opna, 0xB4u + b + c, 0xC0);
}

static void fm_key(int ch, int on) {
  unsigned b = ch >= 3 ? 4u : 0u, c = (unsigned)ch % 3u;
  opna_writereg(&S.opna, 0x28, (on ? 0xF0u : 0x00u) | b | c);
}

static void fm_freq(int ch, int note, int bend) {
  if (note < 0) note = 0;
  if (note > 127) note = 127;
  unsigned b = ch >= 3 ? 0x100u : 0u, c = (unsigned)ch % 3u;
  int blk = studio_note_blk[note];
  int fnum = studio_note_fnum[note];
  /* ±8192 bend is about ±2 semitones; use a 12.2% fnum shift. */
  fnum += (bend * fnum) / 65536;
  while (fnum > 2047 && blk < 7) { fnum = (fnum + 1) >> 1; blk++; }
  if (fnum < 1) fnum = 1;
  if (fnum > 2047) fnum = 2047;
  opna_writereg(&S.opna, 0xA4u + b + c, ((unsigned)blk << 3) | ((unsigned)fnum >> 8));
  opna_writereg(&S.opna, 0xA0u + b + c, (unsigned)fnum & 0xff);
}

static unsigned pan_bits(uint8_t pan) {
  if (pan < 32) return 0x80;
  if (pan > 96) return 0x40;
  return 0xC0;
}

static int effective_vel(const struct MidiVoice *v) {
  int vel = (v->vel * S.volume[v->ch]) / 127;
  vel = (vel * S.expression[v->ch]) / 127;
  return vel < 1 ? 1 : vel;
}

static void fm_apply_volume(int vi) {
  const struct MidiVoice *v = &S.fm[vi];
  const struct st_patch *p = &st_patches[v->patch % ST_PATCHES];
  int att = (127 - effective_vel(v)) * 48 / 127;
  unsigned b = vi >= 3 ? 0x100u : 0u, c = (unsigned)vi % 3u;
  for (int s = 0; s < 4; s++) {
    int tl = p->op[s].tl + ((st_patch_carriers(p->alg) & (1u << s)) ? att : 0);
    if (tl > 127) tl = 127;
    opna_writereg(&S.opna, 0x40u + b + c + 4u * (unsigned)s, (unsigned)tl);
  }
}

static void fm_apply_pan(int vi) {
  unsigned b = vi >= 3 ? 0x100u : 0u, c = (unsigned)vi % 3u;
  opna_writereg(&S.opna, 0xB4u + b + c,
                pan_bits(S.pan[S.fm[vi].ch]));
}

static void ssg_freq(int ch, int note, int bend) {
  int tp = studio_note_ssg[note < 0 ? 0 : (note > 127 ? 127 : note)];
  tp -= (bend * tp) / 65536;
  if (tp < 1) tp = 1;
  if (tp > 4095) tp = 4095;
  opna_writereg(&S.opna, 0x00u + 2u * (unsigned)ch, (unsigned)tp & 0xff);
  opna_writereg(&S.opna, 0x01u + 2u * (unsigned)ch, ((unsigned)tp >> 8) & 0x0f);
}

static void ssg_apply_volume(int vi) {
  const struct MidiVoice *v = &S.ssg[vi];
  int vol = (effective_vel(v) * 15) / 127;
  if (vol < 1) vol = 1;
  opna_writereg(&S.opna, 0x08u + (unsigned)vi, (unsigned)vol);
}

static void apply_volume_channel(int ch) {
  for (int i = 0; i < 6; i++)
    if (S.fm[i].active && S.fm[i].ch == ch) fm_apply_volume(i);
  for (int i = 0; i < 3; i++)
    if (S.ssg[i].active && S.ssg[i].ch == ch) ssg_apply_volume(i);
}

static void apply_pan_channel(int ch) {
  for (int i = 0; i < 6; i++)
    if (S.fm[i].active && S.fm[i].ch == ch) fm_apply_pan(i);
}

static void apply_pitch_channel(int ch, int extra) {
  int bend = S.bend[ch] + extra;
  for (int i = 0; i < 6; i++)
    if (S.fm[i].active && S.fm[i].ch == ch) fm_freq(i, S.fm[i].note, bend);
  for (int i = 0; i < 3; i++)
    if (S.ssg[i].active && S.ssg[i].ch == ch) ssg_freq(i, S.ssg[i].note, bend);
}

static const int8_t lfo_tri[64] = {
  0,4,8,12,16,20,24,28,32,36,40,44,48,52,56,60,
  64,68,72,76,80,84,88,92,96,100,104,108,112,116,120,124,
  127,124,120,116,112,108,104,100,96,92,88,84,80,76,72,68,
  64,60,56,52,48,44,40,36,32,28,24,20,16,12,8,4
};

static void fm_note_on(int ch, int note, int vel, int patch, int bend) {
  fm_key(ch, 0);
  fm_patch_write(ch, patch);
  fm_freq(ch, note, bend);
  const struct st_patch *p = &st_patches[patch % ST_PATCHES];
  int att = (127 - vel) * 48 / 127;
  unsigned b = ch >= 3 ? 0x100u : 0u, c = (unsigned)ch % 3u;
  for (int s = 0; s < 4; s++) {
    int tl = p->op[s].tl + ((st_patch_carriers(p->alg) & (1u << s)) ? att : 0);
    if (tl > 127) tl = 127;
    opna_writereg(&S.opna, 0x40u + b + c + 4u * (unsigned)s, (unsigned)tl);
  }
  fm_key(ch, 1);
}

static void ssg_note_on(int ch, int note, int vel, int bend) {
  (void)vel;
  ssg_freq(ch, note, bend);
  opna_writereg(&S.opna, 0x08u + (unsigned)ch, 1);
}

static void ssg_off(int ch) {
  opna_writereg(&S.opna, 0x08u + (unsigned)ch, 0);
}

static void drum_hit(int d, int vel) {
  int lvl = (vel * 31) / 127;
  if (lvl < 1) lvl = 1;
  opna_writereg(&S.opna, 0x18u + (unsigned)d, 0xC0u | (unsigned)lvl);
  opna_writereg(&S.opna, 0x10, 1u << (unsigned)d);
}

static void fm_release(int ch) {
  fm_key(ch, 0);
}

static void ssg_release(int ch) {
  ssg_off(ch);
}

static struct MidiVoice *alloc_voice(struct MidiVoice *pool, int n) {
  for (int i = 0; i < n; i++) if (!pool[i].active) {
    pool[i].age = ++S.age;
    return &pool[i];
  }
  int oldest = 0;
  for (int i = 1; i < n; i++) if (pool[i].age < pool[oldest].age) oldest = i;
  struct MidiVoice *v = &pool[oldest];
  v->active = 0;
  return v;
}

static void note_on(uint8_t ch, uint8_t note, uint8_t vel) {
  mon_on(ch, note, vel);
  if (ch == 9) {
    int d = drum_index(note);
    if (d >= 0) drum_hit(d, vel);
    return;
  }
  int fv = -1, sv = -1;
  for (int i = 0; i < 6; i++) if (S.fm[i].active && S.fm[i].note == note && S.fm[i].ch == ch) fv = i;
  for (int i = 0; i < 3; i++) if (S.ssg[i].active && S.ssg[i].note == note && S.ssg[i].ch == ch) sv = i;
  if (fv >= 0) { fm_release(fv); S.fm[fv].active = 0; }
  if (sv >= 0) { ssg_release(sv); S.ssg[sv].active = 0; }
  struct MidiVoice *v = nullptr;
  int use_ssg = 0;
  if (ch >= 6) use_ssg = 1;
  if (!use_ssg) {
    v = alloc_voice(S.fm, 6);
    if (v) { v->active = 1; v->sustained = 0; v->note = note; v->vel = vel; v->ch = ch; v->patch = S.patch[ch]; fm_note_on((int)(v - S.fm), note, vel, S.patch[ch], S.bend[ch]); fm_apply_volume((int)(v - S.fm)); fm_apply_pan((int)(v - S.fm)); }
  }
  if (!v) {
    v = alloc_voice(S.ssg, 3);
    if (v) { v->active = 1; v->sustained = 0; v->note = note; v->vel = vel; v->ch = ch; v->patch = 0; ssg_note_on((int)(v - S.ssg), note, vel, S.bend[ch]); ssg_apply_volume((int)(v - S.ssg)); }
  }
}

static void note_off(uint8_t ch, uint8_t note) {
  if (!S.sustain[ch]) mon_off(ch, note);
  for (int i = 0; i < 6; i++) {
    if (S.fm[i].active && S.fm[i].ch == ch && S.fm[i].note == note) {
      if (S.sustain[ch]) { S.fm[i].sustained = 1; }
      else { fm_release(i); S.fm[i].active = 0; }
    }
  }
  for (int i = 0; i < 3; i++) {
    if (S.ssg[i].active && S.ssg[i].ch == ch && S.ssg[i].note == note) {
      if (S.sustain[ch]) S.ssg[i].sustained = 1;
      else { ssg_release(i); S.ssg[i].active = 0; }
    }
  }
}

static void all_notes_off(void) {
  mon_clear();
  for (int i = 0; i < 6; i++) if (S.fm[i].active) { fm_release(i); S.fm[i].active = 0; }
  for (int i = 0; i < 3; i++) if (S.ssg[i].active) { ssg_release(i); S.ssg[i].active = 0; }
}

static void handle(const struct MidiEvent &e) {
  uint8_t type = e.status & 0xF0;
  uint8_t ch = e.status & 0x0F;
  switch (type) {
  case 0x80: note_off(ch, e.d1); break;
  case 0x90: if (e.d2) note_on(ch, e.d1, e.d2); else note_off(ch, e.d1); break;
  case 0xB0:
    if (e.d1 == 64) {
      S.sustain[ch] = e.d2 >= 64;
      if (!S.sustain[ch]) {
        for (int i = 0; i < 6; i++) if (S.fm[i].active && S.fm[i].sustained) { fm_release(i); S.fm[i].active = 0; }
        for (int i = 0; i < 3; i++) if (S.ssg[i].active && S.ssg[i].sustained) { ssg_release(i); S.ssg[i].active = 0; }
        mon_clear();
      }
    } else if (e.d1 == 120 || e.d1 == 123) {
      all_notes_off();
    } else if (e.d1 == 7) {
      S.volume[ch] = e.d2;
      apply_volume_channel(ch);
    } else if (e.d1 == 11) {
      S.expression[ch] = e.d2;
      apply_volume_channel(ch);
    } else if (e.d1 == 10) {
      S.pan[ch] = e.d2;
      apply_pan_channel(ch);
    } else if (e.d1 == 1) {
      S.mod[ch] = e.d2;
    } else if (e.d1 == 121) {
      S.bend[ch] = 0;
      S.volume[ch] = 127;
      S.expression[ch] = 127;
      S.pan[ch] = 64;
      S.mod[ch] = 0;
      S.pressure[ch] = 0;
      S.sustain[ch] = 0;
      all_notes_off();
      apply_volume_channel(ch);
      apply_pan_channel(ch);
      apply_pitch_channel(ch, 0);
    }
    break;
  case 0xC0:
    S.patch[ch] = e.d1 % ST_PATCHES;
    break;
  case 0xD0:
    S.pressure[ch] = e.d1;
    break;
  case 0xA0:
    S.pressure[ch] = e.d2 > S.pressure[ch] ? e.d2 : S.pressure[ch];
    break;
  case 0xE0: {
    int value = ((int)e.d2 << 7) | e.d1;
    S.bend[ch] = (int16_t)(value - 8192);
    apply_pitch_channel(ch, 0);
    break;
  }
  default: break;
  }
}

void midi_synth_init(void) {
  memset(&S, 0, sizeof(S));
  opna_reset(&S.opna);
  opna_writereg(&S.opna, 0x07, 0x38);  /* SSG A/B/C tone on, noise off */
  opna_writereg(&S.opna, 0x11, 0x3f);  /* rhythm total level: loud */
  for (int i = 0; i < 16; i++) {
    S.patch[i] = (uint8_t)(i % ST_PATCHES);
    S.volume[i] = 127;
    S.expression[i] = 127;
    S.pan[i] = 64;
    S.bend[i] = 0;
    S.mod[i] = 0;
    S.pressure[i] = 0;
    S.mod_phase[i] = 0;
  }
  s_q = xQueueCreate(128, sizeof(struct MidiEvent));
}

int midi_synth_active(void) { return S.active; }

void midi_synth_event(uint8_t status, uint8_t d1, uint8_t d2) {
  if (status >= 0xF0 || !s_q) return;
  S.seen = 1;
  S.last_event_us = (uint32_t)esp_timer_get_time();
  if ((status & 0xF0) == 0x90 && d2 && !S.active) {
    studio_lock();
    studio_play(0);
    pmd_audio_stop();
    opna_reset(&S.opna);
    opna_writereg(&S.opna, 0x07, 0x38);
    opna_writereg(&S.opna, 0x11, 0x3f);
    S.active = 1;
    studio_unlock();
  }
  struct MidiEvent e = { status, d1, d2 };
  xQueueSend(s_q, &e, 0);
}

void midi_synth_process(void) {
  if (!S.active) return;
  struct MidiEvent e;
  while (xQueueReceive(s_q, &e, 0) == pdTRUE) handle(e);

  /* Software vibrato: 64-step triangle, updated once per audio block. */
  for (int ch = 0; ch < 16; ch++) {
    int depth = S.mod[ch] > S.pressure[ch] ? S.mod[ch] : S.pressure[ch];
    if (!depth) continue;
    S.mod_phase[ch] = (uint8_t)((S.mod_phase[ch] + 2) & 63);
    int lfo = (lfo_tri[S.mod_phase[ch]] * depth * 1200) / (127 * 127);
    apply_pitch_channel(ch, lfo);
  }
}

void midi_synth_render(int16_t *buf, int frames) {
  opna_mix(&S.opna, buf, (unsigned)frames);
}

void midi_synth_all_notes_off(void) {
  if (!S.active) return;
  all_notes_off();
}

void midi_synth_system(uint8_t status) {
  /* Realtime transport: stop/reset silences notes; clock is consumed but the
     synth has no internal sequencer to slave. */
  if (status == 0xfc || status == 0xff) all_notes_off();
}

void midi_synth_monitor(struct MidiMonitor *out) {
  if (!out) return;
  portENTER_CRITICAL(&s_mon_mux);
  *out = S.mon;
  portEXIT_CRITICAL(&s_mon_mux);
}

int midi_synth_monitor_active(void) {
  if (S.active) return 1;
  if (!S.seen) return 0;
  return (uint32_t)(esp_timer_get_time() - S.last_event_us) < 5000000u;
}

void midi_synth_stop(void) {
  S.active = 0;
  S.seen = 0;
  if (s_q) xQueueReset(s_q);
  mon_clear();
  memset(S.fm, 0, sizeof(S.fm));
  memset(S.ssg, 0, sizeof(S.ssg));
  memset(S.sustain, 0, sizeof(S.sustain));
  for (int i = 0; i < 16; i++) {
    S.volume[i] = 127; S.expression[i] = 127; S.pan[i] = 64; S.bend[i] = 0;
    S.mod[i] = 0; S.pressure[i] = 0; S.mod_phase[i] = 0;
  }
  S.age = 0;
  opna_reset(&S.opna);
}
