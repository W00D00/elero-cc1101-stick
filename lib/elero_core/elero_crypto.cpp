#include "elero_crypto.h"

namespace elero {

namespace {

const uint8_t kEncodeTable[16] = {0x08, 0x02, 0x0d, 0x01, 0x0f, 0x0e, 0x07, 0x05,
                                  0x09, 0x0c, 0x00, 0x0a, 0x03, 0x04, 0x0b, 0x06};
const uint8_t kDecodeTable[16] = {0x0a, 0x03, 0x01, 0x0c, 0x0d, 0x07, 0x0f, 0x06,
                                  0x00, 0x08, 0x0b, 0x0e, 0x09, 0x02, 0x05, 0x04};

uint8_t odd_parity_bit(uint8_t b) {
  uint8_t ones = 0;
  for (uint8_t i = 0; i < 8; i++) ones += (b >> i) & 1;
  return ones & 1;
}

void calc_parity(uint8_t *msg) {
  uint8_t p = 0;
  for (uint8_t i = 0; i < 4; i++) {
    p |= odd_parity_bit(msg[i * 2]) ^ odd_parity_bit(msg[i * 2 + 1]);
    p <<= 1;
  }
  msg[7] = (uint8_t)(p << 3);
}

void add_r20(uint8_t *msg, uint8_t r20, uint8_t start, uint8_t end) {
  for (uint8_t i = start; i < end; i++) {
    uint8_t d = msg[i];
    uint8_t ln = (uint8_t)(d + r20) & 0x0F;
    uint8_t hn = (uint8_t)((d & 0xF0) + (r20 & 0xF0));
    msg[i] = hn | ln;
    r20 = (uint8_t)(r20 - 0x22);
  }
}

void sub_r20(uint8_t *msg, uint8_t r20, uint8_t start, uint8_t end) {
  for (uint8_t i = start; i < end; i++) {
    uint8_t d = msg[i];
    uint8_t ln = (uint8_t)(d - r20) & 0x0F;
    uint8_t hn = (uint8_t)((d & 0xF0) - (r20 & 0xF0));
    msg[i] = hn | ln;
    r20 = (uint8_t)(r20 - 0x22);
  }
}

void substitute(uint8_t *msg, const uint8_t *table) {
  for (uint8_t i = 0; i < 8; i++) {
    msg[i] = (uint8_t)((table[msg[i] >> 4] << 4) | table[msg[i] & 0x0F]);
  }
}

}  // namespace

uint16_t counter_code(uint8_t counter) {
  return (uint16_t)(0x0000 - (uint32_t)counter * 0x708F);
}

void payload_encode(uint8_t msg[8]) {
  const uint8_t x0 = msg[0];
  const uint8_t x1 = msg[1];
  calc_parity(msg);
  add_r20(msg, 0xFE, 0, 8);
  for (uint8_t i = 1; i < 4; i++) {
    msg[i * 2] ^= x0;
    msg[i * 2 + 1] ^= x1;
  }
  substitute(msg, kEncodeTable);
}

void payload_decode(uint8_t msg[8]) {
  substitute(msg, kDecodeTable);
  sub_r20(msg, 0xFE, 0, 2);
  const uint8_t x0 = msg[0];
  const uint8_t x1 = msg[1];
  // The first word was not XORed on encode; XORing it with itself gives 0,
  // matching the reference decoder, so only words 1..3 are touched here.
  for (uint8_t i = 1; i < 4; i++) {
    msg[i * 2] ^= x0;
    msg[i * 2 + 1] ^= x1;
  }
  sub_r20(msg, 0xBA, 2, 8);
}

}  // namespace elero
