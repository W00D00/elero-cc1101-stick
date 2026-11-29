// Elero Transmitter Stick emulator: ESP32 + CC1101.
//
// Speaks the serial protocol of the discontinued Elero Centero / Transmitter
// Stick over USB, so existing Home Assistant / openHAB / FHEM integrations
// can use it unchanged. Setup is done with '$' text commands (see README).
#include <Arduino.h>

#include "cc1101_radio.h"
#include "emulator.h"
#include "nvs_store.h"
#include "stick_protocol.h"

#ifndef PIN_SCK
#error "Define PIN_SCK/PIN_MOSI/PIN_MISO/PIN_CSN/PIN_GDO0 in platformio.ini"
#endif

namespace {

class SerialHost : public emu::Host {
 public:
  void write(const uint8_t *buf, size_t len) override { Serial.write(buf, len); }
  void print(const char *line) override { Serial.println(line); }
};

Cc1101Radio radio(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_CSN, PIN_GDO0);
SerialHost host;
NvsStore store;
emu::Emulator emulator(&radio, &host, &store);
stick::Parser parser;
bool radio_ok = false;

}  // namespace

void setup() {
  Serial.begin(38400);  // ignored by native USB CDC, used by USB-UART bridges
  radio_ok = radio.begin();
  // Own address for $PAIR if none was set: low 3 bytes of the chip's MAC.
  emulator.set_default_address((uint32_t)(ESP.getEfuseMac() >> 24) & 0xFFFFFF);
  emulator.begin();
  // Stay silent on the port: the host integration expects binary frames only.
  // Use "$INFO" in a terminal to check the radio.
}

void loop() {
  const uint32_t now = millis();

  while (Serial.available()) {
    const uint8_t b = (uint8_t)Serial.read();
    switch (parser.feed(b, now)) {
      case stick::Event::Frame:
        emulator.on_frame(parser.frame(), now);
        break;
      case stick::Event::TextLine:
        if (!strcmp(parser.text(), "RADIO")) {
          Serial.printf(
              "# CC1101 %s partnum=%02X version=%02X recoveries=%lu resets=%lu busy=%lu\n",
              radio_ok ? "OK" : "NOT FOUND", radio.part_number(), radio.version(),
              (unsigned long)radio.recoveries(), (unsigned long)radio.resets(),
              (unsigned long)radio.busy_count());
        } else {
          emulator.on_text(parser.text(), now);
        }
        break;
      default:
        break;
    }
  }

  uint8_t buf[64];
  size_t len = 0;
  if (radio_ok && radio.poll_received(buf, &len)) {
    elero::Packet pkt;
    if (elero::parse(buf, len, &pkt)) emulator.on_packet(pkt, now);
  }

  if (radio_ok) radio.service(now);
  emulator.tick(now);
}
