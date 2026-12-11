#include "remote_opna.h"

#include <atomic>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pfm/opna.h"

static struct opna s_chip;
static SemaphoreHandle_t s_lock = nullptr;
static std::atomic<bool> s_active{false};

static void ensure_lock(void) {
  if (!s_lock) s_lock = xSemaphoreCreateMutex();
}

void remote_opna_start(void) {
  ensure_lock();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  opna_reset(&s_chip);
  opna_writereg(&s_chip, 0x07, 0x38); /* SSG tone, noise off */
  opna_writereg(&s_chip, 0x11, 0x3f); /* rhythm total level */
  s_active = true;
  xSemaphoreGive(s_lock);
}

void remote_opna_stop(void) {
  s_active = false;
  if (!s_lock) return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  opna_reset(&s_chip);
  xSemaphoreGive(s_lock);
}

void remote_opna_reg(uint8_t addr, uint8_t data) {
  if (!s_active) return;
  ensure_lock();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (s_active) opna_writereg(&s_chip, addr, data);
  xSemaphoreGive(s_lock);
}

void remote_opna_panic(void) {
  if (!s_active) return;
  ensure_lock();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  for (int ch = 0; ch < 6; ++ch)
    opna_writereg(&s_chip, 0x28, (unsigned)(ch < 3 ? ch : ch + 1));
  for (int ch = 0; ch < 3; ++ch) opna_writereg(&s_chip, 0x08 + ch, 0);
  opna_writereg(&s_chip, 0x10, 0);
  xSemaphoreGive(s_lock);
}

bool remote_opna_active(void) { return s_active; }

void remote_opna_render(int16_t *buf, int frames) {
  if (!s_active) {
    memset(buf, 0, (size_t)frames * 2 * sizeof(int16_t));
    return;
  }
  ensure_lock();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (s_active) opna_mix(&s_chip, buf, (unsigned)frames);
  else memset(buf, 0, (size_t)frames * 2 * sizeof(int16_t));
  xSemaphoreGive(s_lock);
}
