#pragma once
#include <stdint.h>

/* Board-side OPNA for host register streaming (scheme B). */
void remote_opna_start(void);
void remote_opna_stop(void);
void remote_opna_reg(uint8_t addr, uint8_t data);
void remote_opna_panic(void);
bool remote_opna_active(void);
void remote_opna_render(int16_t *buf, int frames);
