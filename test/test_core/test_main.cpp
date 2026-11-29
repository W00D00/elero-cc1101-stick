// Host-side unit tests: `pio test -e native`
#include <string.h>
#include <unity.h>

#include "elero_crypto.h"
#include "elero_packet.h"
#include "radio_watchdog.h"
#include "stick_protocol.h"

void setUp() {}
void tearDown() {}

// Captured from a VarioTel2 remote (QuadCorei8085/elero_protocol, counter=1).
static const uint8_t kCaptured[] = {0x1B, 0x01, 0x44, 0x12, 0x00, 0x01, 0x11, 0x1A, 0x01, 0x0D,
                                    0x1A, 0x01, 0x0D, 0x1A, 0x01, 0x0D, 0x01, 0x11, 0x00, 0x03,
                                    0x54, 0xF4, 0xEE, 0xBC, 0x6C, 0xDE, 0xA4, 0x02};

void test_counter_code() {
  TEST_ASSERT_EQUAL_HEX16(0x0000, elero::counter_code(0));
  TEST_ASSERT_EQUAL_HEX16(0x8F71, elero::counter_code(1));
}

void test_decode_captured_remote_packet() {
  elero::Packet p;
  TEST_ASSERT_TRUE(elero::parse(kCaptured, sizeof(kCaptured), &p));
  TEST_ASSERT_EQUAL_HEX8(0x44, p.pck_inf1);
  TEST_ASSERT_EQUAL_HEX32(0x1A010D, p.src);
  TEST_ASSERT_EQUAL(1, p.num_dst);
  TEST_ASSERT_EQUAL_HEX32(0x11, p.dst[0]);  // short (1 byte) address since pck_inf1 <= 0x60
  // The first two decrypted bytes must be the counter code of counter 1.
  TEST_ASSERT_EQUAL_HEX8(0x8F, p.payload[0]);
  TEST_ASSERT_EQUAL_HEX8(0x71, p.payload[1]);
}

static const uint8_t kCmds[] = {0x00, 0x10, 0x20, 0x24, 0x40, 0x44};

void test_encode_decode_roundtrip_all_counters() {
  for (int c = 0; c < 256; c++) {
    for (uint8_t cmd : kCmds) {
      uint8_t m[8] = {0};
      uint16_t code = elero::counter_code((uint8_t)c);
      m[0] = code >> 8; m[1] = code & 0xff; m[2] = cmd;
      uint8_t orig[8]; memcpy(orig, m, 8);
      elero::payload_encode(m);
      elero::payload_decode(m);
      TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, m, 7);  // byte 7 is parity
    }
  }
}

void test_reencode_matches_capture() {
  // Re-encrypt the decrypted capture: must produce the same air bytes.
  elero::Packet p;
  TEST_ASSERT_TRUE(elero::parse(kCaptured, sizeof(kCaptured), &p));
  uint8_t m[8]; memcpy(m, p.payload, 8);
  elero::payload_encode(m);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(&kCaptured[20], m, 8);
}

void test_build_and_parse_command() {
  elero::Packet p;
  p.counter = 0x2d;
  p.channel = 4;
  p.src = 0xf0d008;
  p.num_dst = 1;
  p.dst[0] = 0xa831e5;
  uint8_t buf[64];
  size_t n = elero::build_command(p, elero::kCmdDown, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(30, n);
  TEST_ASSERT_EQUAL_HEX8(0x1d, buf[0]);
  TEST_ASSERT_EQUAL_HEX8(0x6a, buf[2]);
  TEST_ASSERT_EQUAL_HEX8(0x0a, buf[4]);
  TEST_ASSERT_EQUAL_HEX8(0x00, buf[20]);
  TEST_ASSERT_EQUAL_HEX8(0x04, buf[21]);
  elero::Packet q;
  TEST_ASSERT_TRUE(elero::parse(buf, n, &q));
  TEST_ASSERT_EQUAL_HEX32(0xa831e5, q.dst[0]);
  TEST_ASSERT_EQUAL_HEX32(0xf0d008, q.src);
  TEST_ASSERT_EQUAL_HEX32(0xf0d008, q.fwd);
  TEST_ASSERT_EQUAL(4, q.channel);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdDown, elero::command_of(q));
}

void test_build_multi_destination() {
  elero::Packet p;
  p.src = 0x123456;
  p.num_dst = 3;
  p.dst[0] = 1; p.dst[1] = 2; p.dst[2] = 3;
  uint8_t buf[64];
  size_t n = elero::build_command(p, elero::kCmdUp, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(17 + 9 + 10, n);
  elero::Packet q;
  TEST_ASSERT_TRUE(elero::parse(buf, n, &q));
  TEST_ASSERT_EQUAL(3, q.num_dst);
  TEST_ASSERT_EQUAL_HEX32(3, q.dst[2]);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdUp, elero::command_of(q));
}

void test_parse_rejects_garbage() {
  uint8_t junk[5] = {0x3f, 1, 2, 3, 4};
  elero::Packet p;
  TEST_ASSERT_FALSE(elero::parse(junk, sizeof(junk), &p));
}

static void feed_all(stick::Parser &ps, const uint8_t *b, size_t n, stick::Event *last) {
  for (size_t i = 0; i < n; i++) *last = ps.feed(b[i], 0);
}

void test_stick_checksums() {
  uint8_t out[8];
  // Easy Check: AA 02 4A -> cs = 0x100 - (0xAA+0x02+0x4A) = 0x0A
  TEST_ASSERT_EQUAL(4, stick::build_check(out));
  TEST_ASSERT_EQUAL_HEX8(0x0A, out[3]);
  // Easy Send channel 1 up: AA 05 4C 00 01 20 -> sum 0x11C -> cs 0xE4
  stick::build_send(stick::channel_bit(1), 0x20, out);
  TEST_ASSERT_EQUAL_HEX8(0xE4, out[6]);
}

void test_stick_parser_frames_and_text() {
  stick::Parser ps;
  stick::Event ev = stick::Event::None;
  uint8_t f[8];
  size_t n = stick::build_send(0x4001, 0x40, f);
  feed_all(ps, f, n, &ev);
  TEST_ASSERT_EQUAL((int)stick::Event::Frame, (int)ev);
  TEST_ASSERT_EQUAL_HEX8(stick::kEasySend, ps.frame().cmd);
  TEST_ASSERT_EQUAL_HEX16(0x4001, ps.frame().mask());
  TEST_ASSERT_EQUAL_HEX8(0x40, ps.frame().data[2]);

  f[n - 1] ^= 1;  // corrupt checksum
  feed_all(ps, f, n, &ev);
  TEST_ASSERT_EQUAL((int)stick::Event::BadFrame, (int)ev);

  const char *line = "$LIST\n";
  feed_all(ps, (const uint8_t *)line, strlen(line), &ev);
  TEST_ASSERT_EQUAL((int)stick::Event::TextLine, (int)ev);
  TEST_ASSERT_EQUAL_STRING("LIST", ps.text());

  // A '$' inside a binary frame (0x24 = tilt command) must not start text mode.
  n = stick::build_send(0x0002, 0x24, f);
  feed_all(ps, f, n, &ev);
  TEST_ASSERT_EQUAL((int)stick::Event::Frame, (int)ev);
  TEST_ASSERT_EQUAL_HEX8(0x24, ps.frame().data[2]);
}

void test_stick_parser_drops_stale_partial_frame() {
  stick::Parser ps;
  ps.feed(0xAA, 0);
  ps.feed(0x05, 1);
  uint8_t f[8];
  size_t n = stick::build_check(f);
  stick::Event ev = stick::Event::None;
  for (size_t i = 0; i < n; i++) ev = ps.feed(f[i], 1000);
  TEST_ASSERT_EQUAL((int)stick::Event::Frame, (int)ev);
  TEST_ASSERT_EQUAL_HEX8(stick::kEasyCheck, ps.frame().cmd);
}


// Known-answer vectors from manuschillerdev/esphome-elero
// (tests/unit/test_encryption_vectors.cpp, MIT License, Copyright (c) 2024
// pfriedrich84). They come from a different implementation that is used with
// real motors, so matching them shows our encryption is byte-identical.
struct RefVector {
  uint8_t counter;
  uint8_t plain[8];
  uint8_t cipher[8];
};
static const RefVector kRefVectors[] = {
    {1, {0x8F, 0x71, 0x20, 0, 0, 0, 0, 0}, {0x54, 0xF4, 0xEE, 0xBC, 0x6C, 0xDE, 0xA4, 0x02}},
    {42, {0x88, 0x8A, 0x40, 0, 0, 0, 0, 0}, {0x57, 0xE7, 0x5D, 0x2D, 0x6B, 0x4B, 0xA0, 0xE0}},
    {255, {0xE1, 0x8F, 0x10, 0, 0, 0, 0, 0}, {0x46, 0xEA, 0xDA, 0x25, 0xC5, 0x4A, 0x41, 0xE6}},
    {100, {0x08, 0x24, 0, 0, 0, 0, 0x01, 0}, {0x67, 0x68, 0xAD, 0xA3, 0x5B, 0x58, 0x1A, 0x9F}},
    {1, {0x8F, 0x71, 0x24, 0, 0, 0, 0, 0}, {0x54, 0xF4, 0xE2, 0xBC, 0x6C, 0xDE, 0xA4, 0xB2}},
};

void test_reference_encryption_vectors() {
  for (const RefVector &v : kRefVectors) {
    const uint16_t code = elero::counter_code(v.counter);
    TEST_ASSERT_EQUAL_HEX8(v.plain[0], code >> 8);
    TEST_ASSERT_EQUAL_HEX8(v.plain[1], code & 0xff);
    uint8_t m[8];
    memcpy(m, v.plain, 8);
    elero::payload_encode(m);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(v.cipher, m, 8);
    memcpy(m, v.cipher, 8);
    elero::payload_decode(m);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&v.plain[2], &m[2], 5);  // command .. state
  }
}

void test_address_width_by_packet_type() {
  TEST_ASSERT_TRUE(elero::uses_long_address(0x6a));
  TEST_ASSERT_TRUE(elero::uses_long_address(0x69));
  TEST_ASSERT_TRUE(elero::uses_long_address(0xca));
  TEST_ASSERT_TRUE(elero::uses_long_address(0xc9));
  TEST_ASSERT_FALSE(elero::uses_long_address(0x44));
  TEST_ASSERT_FALSE(elero::uses_long_address(0x45));
  TEST_ASSERT_FALSE(elero::uses_long_address(0x70));  // pairing: 1-byte selector despite > 0x60
}

void test_build_pairing_packet() {
  elero::Packet p;
  p.counter = 7;
  p.pck_inf1 = elero::kPckInfProgram;
  p.pck_inf2 = 0x10;
  p.hop = 0x00;
  p.channel = 3;
  p.src = 0x123456;
  p.num_dst = 1;
  p.dst[0] = 3;
  p.payload_plain[1] = 0x03;
  uint8_t buf[64];
  size_t n = elero::build_command(p, elero::kCmdProgram, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(28, n);           // same size as a remote's button packet
  TEST_ASSERT_EQUAL_HEX8(0x1B, buf[0]);
  TEST_ASSERT_EQUAL_HEX8(0x03, buf[17]);  // 1-byte channel selector
  TEST_ASSERT_EQUAL_HEX8(0x00, buf[18]);
  TEST_ASSERT_EQUAL_HEX8(0x03, buf[19]);
  elero::Packet q;
  TEST_ASSERT_TRUE(elero::parse(buf, n, &q));
  TEST_ASSERT_EQUAL_HEX32(3, q.dst[0]);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdProgram, elero::command_of(q));
}

void test_radio_watchdog() {
  using A = elero::RadioWatchdog::Action;
  elero::RadioWatchdog w;
  TEST_ASSERT_TRUE(w.check(0x0D) == A::None);       // RX
  TEST_ASSERT_TRUE(w.check(0x13) == A::None);       // TX in progress
  TEST_ASSERT_TRUE(w.check(0x11) == A::FlushRx);    // RX FIFO overflow
  TEST_ASSERT_TRUE(w.check(0x0D) == A::None);       // recovered
  TEST_ASSERT_TRUE(w.check(0x01) == A::RestartRx);  // IDLE
  TEST_ASSERT_TRUE(w.check(0x01) == A::RestartRx);
  TEST_ASSERT_TRUE(w.check(0x01) == A::Reinit);     // 3rd failure in a row
  TEST_ASSERT_TRUE(w.check(0x00) == A::Reinit);     // SLEEP: unexpected
  TEST_ASSERT_EQUAL(5, w.recoveries());
  TEST_ASSERT_EQUAL(2, w.resets());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_counter_code);
  RUN_TEST(test_reference_encryption_vectors);
  RUN_TEST(test_address_width_by_packet_type);
  RUN_TEST(test_build_pairing_packet);
  RUN_TEST(test_radio_watchdog);
  RUN_TEST(test_decode_captured_remote_packet);
  RUN_TEST(test_encode_decode_roundtrip_all_counters);
  RUN_TEST(test_reencode_matches_capture);
  RUN_TEST(test_build_and_parse_command);
  RUN_TEST(test_build_multi_destination);
  RUN_TEST(test_parse_rejects_garbage);
  RUN_TEST(test_stick_checksums);
  RUN_TEST(test_stick_parser_frames_and_text);
  RUN_TEST(test_stick_parser_drops_stale_partial_frame);
  return UNITY_END();
}
