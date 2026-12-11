#pragma once
#include <stdint.h>

void midi_synth_init(void);
void midi_synth_event(uint8_t status, uint8_t d1, uint8_t d2);
int  midi_synth_active(void);
void midi_synth_stop(void);
void midi_synth_all_notes_off(void);
void midi_synth_system(uint8_t status);
void midi_synth_process(void);
void midi_synth_render(int16_t *buf, int frames);
