#include "remote_opna.h"

#include <atomic>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pfm/opna.h"

static struct opna s_chip;
static SemaphoreHandle_t s_lock = nullptr;
static std::atomic<bool> s_active{false};
static bool s_started = false;
static uint32_t s_pos = 0;
static uint32_t s_writes = 0;

static const int QCAP = 512;
static struct remote_reg s_q[QCAP];
static int s_qh = 0, s_qt = 0, s_qn = 0;

static struct remote_reg s_log[16];
static int s_log_n = 0, s_log_pos = 0;

static void ensure_lock(void) {
  if (!s_lock) s_lock = xSemaphoreCreateMutex();
}

static void push_reg(uint8_t addr, uint8_t data, uint32_t frame) {
  if (s_qn >= QCAP) {
    s_qh = (s_qh + 1) % QCAP;
    s_qn--;
  }
  s_q[s_qt] = {frame, addr, data};
  s_qt = (s_qt + 1) % QCAP;
  s_qn++;
  s_log[s_log_pos] = {frame, addr, data};
  s_log_pos = (s_log_pos + 1) % 16;
  if (s_log_n < 16) s_log_n++;
  s_writes++;
}

void remote_opna_start(void) {
  ensure_lock();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  opna_reset(&s_chip);
  opna_writereg(&s_chip, 0x07, 0x38);
  opna_writereg(&s_chip, 0x11, 0x3f);
  s_qh = s_qt = s_qn = 0;
  s_log_n = s_log_pos = 0;
  s_writes = 0;
  s_started = false;
  s_pos = 0;
  s_active = true;
  xSemaphoreGive(s_lock);
}

void remote_opna_stop(void) {
  s_active = false;
  if (!s_lock) return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_qh = s_qt = s_qn = 0;
  s_started = false;
  s_pos = 0;
  opna_reset(&s_chip);
  xSemaphoreGive(s_lock);
}

void remote_opna_reg(uint8_t addr, uint8_t data, uint32_t frame) {
  if (!s_active) return;
  ensure_lock();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (s_active) push_reg(addr, data, frame);
  xSemaphoreGive(s_lock);
}

void remote_opna_panic(void) {
  if (!s_active) return;
  ensure_lock();
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_qh = s_qt = s_qn = 0;
  s_started = false;
  s_pos = 0;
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
  if (!s_active) {
    memset(buf, 0, (size_t)frames * 2 * sizeof(int16_t));
    xSemaphoreGive(s_lock);
    return;
  }
  if (!s_started) {
    if (!s_qn) {
      memset(buf, 0, (size_t)frames * 2 * sizeof(int16_t));
      xSemaphoreGive(s_lock);
      return;
    }
    s_pos = s_q[s_qh].frame;
    s_started = true;
  }
  int done = 0;
  while (done < frames) {
    while (s_qn && s_q[s_qh].frame <= s_pos) {
      opna_writereg(&s_chip, s_q[s_qh].addr, s_q[s_qh].data);
      s_qh = (s_qh + 1) % QCAP;
      s_qn--;
    }
    unsigned avail = (unsigned)(frames - done);
    if (s_qn) {
      uint32_t d = s_q[s_qh].frame > s_pos ? s_q[s_qh].frame - s_pos : 0;
      if (d == 0) continue;
      if (d < avail) avail = d;
    }
    opna_mix(&s_chip, buf + done * 2, avail);
    s_pos += avail;
    done += (int)avail;
  }
  xSemaphoreGive(s_lock);
}

void remote_opna_snapshot(struct remote_snapshot *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  if (!s_lock) return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  out->writes = s_writes;
  out->frame = s_pos;
  out->count = s_log_n;
  for (int i = 0; i < s_log_n; ++i)
    out->last[i] = s_log[(s_log_pos - s_log_n + i + 16) % 16];
  xSemaphoreGive(s_lock);
}
