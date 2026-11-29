#include "stick_protocol.h"

namespace stick {

static const uint32_t kFrameGapMs = 200;

uint8_t checksum(const uint8_t *data, size_t len) {
  uint8_t sum = 0;
  for (size_t i = 0; i < len; i++) sum = (uint8_t)(sum + data[i]);
  return (uint8_t)(0x100 - sum);
}

Event Parser::feed(uint8_t b, uint32_t now_ms) {
  if (state_ != State::Idle && state_ != State::Text && now_ms - last_ms_ > kFrameGapMs) {
    state_ = State::Idle;
  }
  last_ms_ = now_ms;

  switch (state_) {
    case State::Idle:
      if (b == kHeader) {
        buf_[0] = b;
        pos_ = 1;
        state_ = State::Len;
      } else if (b == '$') {
        text_pos_ = 0;
        state_ = State::Text;
      }
      return Event::None;

    case State::Len:
      if (b < 2 || b > sizeof(buf_) - 2) {
        state_ = State::Idle;
        return Event::BadFrame;
      }
      buf_[pos_++] = b;
      len_ = b;
      state_ = State::Body;
      return Event::None;

    case State::Body:
      buf_[pos_++] = b;
      if (pos_ < len_ + 2) return Event::None;
      state_ = State::Idle;
      if (checksum(buf_, pos_ - 1) != buf_[pos_ - 1]) return Event::BadFrame;
      frame_.cmd = buf_[2];
      frame_.data_len = (uint8_t)(len_ - 2);
      for (uint8_t i = 0; i < frame_.data_len && i < sizeof(frame_.data); i++) {
        frame_.data[i] = buf_[3 + i];
      }
      return Event::Frame;

    case State::Text:
      if (b == '\n' || b == '\r') {
        text_[text_pos_] = 0;
        state_ = State::Idle;
        return Event::TextLine;
      }
      if (text_pos_ < sizeof(text_) - 1) text_[text_pos_++] = (char)b;
      return Event::None;
  }
  return Event::None;
}

static size_t finish(uint8_t *out, size_t n) {
  out[n] = checksum(out, n);
  return n + 1;
}

size_t build_confirm(uint16_t mask, uint8_t *out) {
  out[0] = kHeader; out[1] = 0x04; out[2] = kEasyConfirm;
  out[3] = (uint8_t)(mask >> 8); out[4] = (uint8_t)mask;
  return finish(out, 5);
}

size_t build_ack(uint16_t mask, uint8_t status, uint8_t *out) {
  out[0] = kHeader; out[1] = 0x05; out[2] = kEasyAck;
  out[3] = (uint8_t)(mask >> 8); out[4] = (uint8_t)mask; out[5] = status;
  return finish(out, 6);
}

size_t build_send(uint16_t mask, uint8_t command, uint8_t *out) {
  out[0] = kHeader; out[1] = 0x05; out[2] = kEasySend;
  out[3] = (uint8_t)(mask >> 8); out[4] = (uint8_t)mask; out[5] = command;
  return finish(out, 6);
}

size_t build_info(uint16_t mask, uint8_t *out) {
  out[0] = kHeader; out[1] = 0x04; out[2] = kEasyInfo;
  out[3] = (uint8_t)(mask >> 8); out[4] = (uint8_t)mask;
  return finish(out, 5);
}

size_t build_check(uint8_t *out) {
  out[0] = kHeader; out[1] = 0x02; out[2] = kEasyCheck;
  return finish(out, 3);
}

}  // namespace stick
