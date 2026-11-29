// Serial protocol of the Elero Centero / "Transmitter Stick" (USB, 38400 8N1),
// as used by the Home Assistant, openHAB and FHEM integrations.
//
// Every frame:  0xAA <len> <cmd> <data...> <checksum>
//   len      = number of bytes after the len byte, checksum included
//   checksum = (0x100 - sum of all previous bytes) & 0xFF
//              (so that the sum of the whole frame is 0 mod 256)
//
// Host -> stick
//   Easy Check  AA 02 4A cs              which channels are learned?
//   Easy Send   AA 05 4C hi lo cmd cs    send command to channel mask
//   Easy Info   AA 04 4E hi lo cs        ask status of channel mask
// Stick -> host
//   Easy Confirm AA 04 4B hi lo cs       learned channel mask
//   Easy Ack     AA 05 4D hi lo st cs    status of a channel
//
// Channel mask: bit (n-1) = channel n, n = 1..15; hi byte sent first.
//
// Besides binary frames, this firmware accepts text console lines that start
// with '$' and end with '\n'. The original integrations never send '$' at
// frame start, so both can share one serial port.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace stick {

static const uint8_t kHeader = 0xAA;
static const uint8_t kEasyCheck = 0x4A;
static const uint8_t kEasyConfirm = 0x4B;
static const uint8_t kEasySend = 0x4C;
static const uint8_t kEasyAck = 0x4D;
static const uint8_t kEasyInfo = 0x4E;

static const uint8_t kMaxChannels = 15;

// Status bytes (identical to the blind's RF status byte)
static const uint8_t kStNoInfo = 0x00;
static const uint8_t kStTop = 0x01;
static const uint8_t kStBottom = 0x02;
static const uint8_t kStIntermediate = 0x03;
static const uint8_t kStTilt = 0x04;
static const uint8_t kStBlocking = 0x05;
static const uint8_t kStOverheated = 0x06;
static const uint8_t kStTimeout = 0x07;
static const uint8_t kStStartUp = 0x08;
static const uint8_t kStStartDown = 0x09;
static const uint8_t kStMovingUp = 0x0a;
static const uint8_t kStMovingDown = 0x0b;
static const uint8_t kStStopped = 0x0d;
static const uint8_t kStTopTilt = 0x0e;
static const uint8_t kStBottomIntermediate = 0x0f;
static const uint8_t kStSwitchedOff = 0x10;
static const uint8_t kStSwitchedOn = 0x11;

uint8_t checksum(const uint8_t *data, size_t len);

struct Frame {
  uint8_t cmd = 0;
  uint8_t data[8] = {0};
  uint8_t data_len = 0;
  uint16_t mask() const { return data_len >= 2 ? (uint16_t)((data[0] << 8) | data[1]) : 0; }
};

enum class Event { None, Frame, BadFrame, TextLine };

class Parser {
 public:
  // Feed one byte. now_ms is used to drop half-received frames after a gap.
  Event feed(uint8_t b, uint32_t now_ms);
  const Frame &frame() const { return frame_; }
  const char *text() const { return text_; }

 private:
  enum class State { Idle, Len, Body, Text } state_ = State::Idle;
  uint8_t buf_[16] = {0};
  uint8_t pos_ = 0;
  uint8_t len_ = 0;
  uint32_t last_ms_ = 0;
  Frame frame_;
  char text_[96] = {0};
  uint8_t text_pos_ = 0;
};

// Builders return the frame length written into out (>= 7 bytes required).
size_t build_confirm(uint16_t mask, uint8_t *out);
size_t build_ack(uint16_t mask, uint8_t status, uint8_t *out);
size_t build_send(uint16_t mask, uint8_t command, uint8_t *out);
size_t build_info(uint16_t mask, uint8_t *out);
size_t build_check(uint8_t *out);

inline uint16_t channel_bit(uint8_t channel) {
  return (channel >= 1 && channel <= kMaxChannels) ? (uint16_t)(1u << (channel - 1)) : 0;
}

}  // namespace stick
