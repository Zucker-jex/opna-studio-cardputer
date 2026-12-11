#pragma once
#include <stdint.h>

struct remote_reg {
  uint32_t frame;
  uint8_t addr;
  uint8_t data;
};

struct remote_snapshot {
  uint32_t writes;
  uint32_t frame;
  int count;
  struct remote_reg last[16];
};

/* Board-side OPNA for host register streaming (scheme B). */
void remote_opna_start(void);
void remote_opna_stop(void);
void remote_opna_reg(uint8_t addr, uint8_t data, uint32_t frame);
void remote_opna_panic(void);
bool remote_opna_active(void);
void remote_opna_render(int16_t *buf, int frames);
void remote_opna_snapshot(struct remote_snapshot *out);
