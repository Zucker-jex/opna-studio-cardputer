#pragma once
#include <stdint.h>

#define MIDI_MON_ROWS 10
struct MidiMonitorRow {
  uint8_t active;
  uint8_t note;
  uint8_t vel;
  char label[8];
  uint32_t last_us;
};
struct MidiMonitor {
  struct MidiMonitorRow row[MIDI_MON_ROWS];
  char last[40];
  uint32_t serial;
};

void midi_synth_init(void);
void midi_synth_event(uint8_t status, uint8_t d1, uint8_t d2);
int  midi_synth_active(void);
void midi_synth_stop(void);
void midi_synth_all_notes_off(void);
void midi_synth_system(uint8_t status);
void midi_synth_process(void);
void midi_synth_render(int16_t *buf, int frames);
void midi_synth_monitor(struct MidiMonitor *out);
int  midi_synth_monitor_active(void);
