#include "usb_composite.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "tusb.h"
#include "tinyusb_default_config.h"
#include "class/cdc/cdc_device.h"
#include "class/midi/midi_device.h"
#include "midi_synth.h"
#include "remote_opna.h"

static const char *TAG = "usb";

/* ------------------------------------------------------------------ */
/* Composite descriptors: CDC ACM (logs) + MIDI (DAW)                 */
/* ------------------------------------------------------------------ */

enum {
  ITF_NUM_MIDI = 0,
  ITF_NUM_MIDI_STREAMING,
  ITF_NUM_CDC,
  ITF_NUM_CDC_DATA,
  ITF_COUNT
};

enum {
  EPNUM_MIDI = 1,
  EPNUM_CDC_NOTIF = 0x82,
  EPNUM_CDC_OUT = 0x03,
  EPNUM_CDC_IN = 0x84,
};

#define TUSB_DESC_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MIDI_DESC_LEN + TUD_CDC_DESC_LEN)

static const tusb_desc_device_t s_device_desc = {
  .bLength = sizeof(tusb_desc_device_t),
  .bDescriptorType = TUSB_DESC_DEVICE,
  .bcdUSB = 0x0200,
  .bDeviceClass = TUSB_CLASS_MISC,
  .bDeviceSubClass = MISC_SUBCLASS_COMMON,
  .bDeviceProtocol = MISC_PROTOCOL_IAD,
  .bMaxPacketSize0 = 64,
  .idVendor = 0x303a,
  .idProduct = 0x4001,
  .bcdDevice = 0x0100,
  .iManufacturer = 1,
  .iProduct = 2,
  .iSerialNumber = 3,
  .bNumConfigurations = 1,
};

static const char *s_str_desc[] = {
  (char[]){0x09, 0x04},
  "Zucker",
  "OPNA Studio Cardputer",
  "OPNA-4.1",
  "OPNA Studio Console",
  "OPNA Studio MIDI",
};

static const uint8_t s_cfg_desc[] = {
  TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, TUSB_DESC_TOTAL_LEN, 0, 500),
  TUD_MIDI_DESCRIPTOR(ITF_NUM_MIDI, 5, EPNUM_MIDI, 0x80 | EPNUM_MIDI, 64),
  TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8,
                     EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
};

/* ------------------------------------------------------------------ */
/* CDC log ring                                                        */
/* ------------------------------------------------------------------ */

#define LOG_RING 4096
static char s_log_ring[LOG_RING];
static volatile uint32_t s_log_w = 0, s_log_r = 0;
static portMUX_TYPE s_log_mux = portMUX_INITIALIZER_UNLOCKED;

static int usb_log_vprintf(const char *fmt, va_list ap) {
  char buf[256];
  int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  if (n <= 0) return n;
  if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
  portENTER_CRITICAL(&s_log_mux);
  for (int i = 0; i < n; i++) {
    uint32_t next = (s_log_w + 1) % LOG_RING;
    if (next == s_log_r) break;
    s_log_ring[s_log_w] = buf[i];
    s_log_w = next;
  }
  portEXIT_CRITICAL(&s_log_mux);
  return n;
}

static void log_task(void *) {
  for (;;) {
    if (tud_cdc_connected()) {
      while (s_log_r != s_log_w) {
        char c;
        portENTER_CRITICAL(&s_log_mux);
        c = s_log_ring[s_log_r];
        s_log_r = (s_log_r + 1) % LOG_RING;
        portEXIT_CRITICAL(&s_log_mux);
        tud_cdc_write(&c, 1);
      }
      tud_cdc_write_flush();
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

/* ------------------------------------------------------------------ */
/* MIDI receive                                                        */
/* ------------------------------------------------------------------ */

static void midi_task(void *) {
  uint8_t packet[4];
  for (;;) {
    while (tud_midi_available()) {
      if (tud_midi_packet_read(packet)) {
        uint8_t cin = packet[0] & 0x0f;
        if (cin == 0x0f) {
          uint8_t st = packet[1];
          if (st != 0xf8) ESP_LOGI(TAG, "MIDI RT %02X", st);
          midi_synth_system(st);
        } else if (cin == 0x08 || cin == 0x09 || cin == 0x0a ||
                   cin == 0x0b || cin == 0x0c || cin == 0x0d || cin == 0x0e) {
          ESP_LOGI(TAG, "MIDI %02X %02X %02X", packet[1], packet[2], packet[3]);
          midi_synth_event(packet[1], packet[2], packet[3]);
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

/* Binary host-register stream over CDC:
   A5 5A type len payload xor(type,len,payload). */
static void remote_task(void *) {
  enum { M0, M1, T, L, P, C };
  int st = M0;
  uint8_t type = 0, len = 0, pos = 0, sum = 0;
  uint8_t payload[64];
  for (;;) {
    while (tud_cdc_available()) {
      uint8_t c = 0;
      if (!tud_cdc_read(&c, 1)) break;
      switch (st) {
      case M0: if (c == 0xA5) st = M1; break;
      case M1:
        if (c == 0x5A) st = T;
        else st = (c == 0xA5) ? M1 : M0;
        break;
      case T: type = c; sum = c; st = L; break;
      case L:
        len = c;
        if (len > sizeof(payload)) { st = M0; break; }
        sum ^= c; pos = 0; st = len ? P : C;
        break;
      case P:
        payload[pos++] = c; sum ^= c;
        if (pos >= len) st = C;
        break;
      case C:
        if (c == sum) {
          if (type == 1) remote_opna_start();
          else if (type == 2) remote_opna_stop();
          else if (type == 3 && len == 6) {
            uint32_t f = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                         ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
            remote_opna_reg(payload[4], payload[5], f);
          }
          else if (type == 4) remote_opna_panic();
        }
        st = M0;
        break;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

void usb_composite_init(void) {
  esp_log_set_vprintf(usb_log_vprintf);
  ESP_LOGI(TAG, "TinyUSB composite init");
  tinyusb_config_t cfg = TINYUSB_DEFAULT_CONFIG();
  cfg.descriptor.device = &s_device_desc;
  cfg.descriptor.string = s_str_desc;
  cfg.descriptor.string_count = sizeof(s_str_desc) / sizeof(s_str_desc[0]);
  cfg.descriptor.full_speed_config = s_cfg_desc;
  ESP_ERROR_CHECK(tinyusb_driver_install(&cfg));
  xTaskCreate(log_task, "usb_log", 4096, nullptr, 2, nullptr);
  xTaskCreate(midi_task, "usb_midi", 4096, nullptr, 4, nullptr);
  xTaskCreate(remote_task, "usb_remote", 4096, nullptr, 5, nullptr);
  ESP_LOGI(TAG, "USB composite: MIDI + CDC + remote OPNA");
}

int usb_midi_connected(void) { return tud_mounted() ? 1 : 0; }
