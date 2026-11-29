// CC1101 driver configured for the Elero Proline2 bidirectional protocol
// (EU ~868 MHz band, 76.8 kBaud GFSK, sync word 0xD391, variable length,
// whitening, CRC, appended RSSI/LQI).
#pragma once

#include <Arduino.h>
#include <SPI.h>

#include "emulator.h"
#include "radio_watchdog.h"

class Cc1101Radio : public emu::Radio {
 public:
  Cc1101Radio(int sck, int miso, int mosi, int csn, int gdo0)
      : sck_(sck), miso_(miso), mosi_(mosi), csn_(csn), gdo0_(gdo0) {}

  // Returns false if no CC1101 answers on the SPI bus.
  bool begin();
  bool send(const uint8_t *buf, size_t len, uint8_t repeats, uint32_t gap_ms,
            bool force) override;
  void set_frequency(const uint8_t freq[3]) override;

  // Call from loop(): returns true and fills `buf`/`len` when a packet
  // (CRC already checked by the chip) was received.
  bool poll_received(uint8_t *buf, size_t *len);

  // Call from loop(): every few seconds checks that the chip is still
  // receiving and recovers it if not (see radio_watchdog.h).
  void service(uint32_t now_ms);

  uint8_t part_number();
  uint8_t version();
  uint32_t recoveries() const { return watchdog_.recoveries(); }
  uint32_t resets() const { return watchdog_.resets(); }
  uint32_t busy_count() const { return busy_count_; }

 private:
  static void IRAM_ATTR on_gdo0();
  void select();
  void deselect();
  void strobe(uint8_t cmd);
  void write_reg(uint8_t addr, uint8_t value);
  void write_burst(uint8_t addr, const uint8_t *data, uint8_t len);
  uint8_t read_status(uint8_t addr);
  void read_burst(uint8_t addr, uint8_t *data, uint8_t len);
  void configure();
  void enter_rx();
  bool wait_state(uint8_t state, uint32_t timeout_ms);

  int sck_, miso_, mosi_, csn_, gdo0_;
  uint8_t freq_[3] = {0x21, 0x71, 0x7a};
  static volatile bool packet_flag_;
  elero::RadioWatchdog watchdog_;
  uint32_t last_check_ms_ = 0;
  uint32_t busy_count_ = 0;
};
