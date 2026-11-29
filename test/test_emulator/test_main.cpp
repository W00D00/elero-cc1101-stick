// Host-side tests of the stick emulator logic with a fake radio.
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "emulator.h"

struct FakeRadio : emu::Radio {
  std::vector<std::vector<uint8_t>> sent;
  bool send(const uint8_t *b, size_t n, uint8_t) override {
    sent.emplace_back(b, b + n);
    return true;
  }
  void set_frequency(const uint8_t *) override {}
};

struct FakeHost : emu::Host {
  std::vector<std::vector<uint8_t>> frames;
  std::vector<std::string> lines;
  void write(const uint8_t *b, size_t n) override { frames.emplace_back(b, b + n); }
  void print(const char *l) override { lines.emplace_back(l); }
};

struct FakeStore : emu::Store {
  emu::Config saved;
  int saves = 0;
  bool load(emu::Config *) override { return false; }
  void save(const emu::Config &c) override { saved = c; saves++; }
};

static FakeRadio *radio;
static FakeHost *host;
static FakeStore *store;
static emu::Emulator *em;

void setUp() {
  radio = new FakeRadio;
  host = new FakeHost;
  store = new FakeStore;
  em = new emu::Emulator(radio, host, store);
  em->begin();
  em->on_text("ADDR f0d008", 0);
  em->on_text("CH 1 a831e5", 0);
  em->on_text("CH 3 111111,222222 rf=7 hop=0b", 0);
  host->lines.clear();
}

void tearDown() {
  delete em; delete store; delete host; delete radio;
}

static void frame_in(const uint8_t *f, size_t n, uint32_t now) {
  stick::Parser p;
  for (size_t i = 0; i < n; i++) {
    if (p.feed(f[i], now) == stick::Event::Frame) em->on_frame(p.frame(), now);
  }
}

static elero::Packet status_packet(uint32_t from, uint8_t status) {
  elero::Packet p;
  p.pck_inf1 = 0xca;
  p.src = from;
  p.num_dst = 1;
  p.dst[0] = 0xf0d008;
  p.payload[6] = status;
  p.crc_ok = true;
  return p;
}

void test_easy_check_reports_configured_channels() {
  uint8_t f[8];
  frame_in(f, stick::build_check(f), 0);
  TEST_ASSERT_EQUAL(1, host->frames.size());
  const uint8_t expect[] = {0xAA, 0x04, 0x4B, 0x00, 0x05, (uint8_t)(0x100 - (0xAA + 0x04 + 0x4B + 0x05))};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, host->frames[0].data(), 6);
}

void test_easy_send_transmits_and_acks_with_blind_status() {
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(1), elero::kCmdDown, f), 0);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  elero::Packet p;
  TEST_ASSERT_TRUE(elero::parse(radio->sent[0].data(), radio->sent[0].size(), &p));
  TEST_ASSERT_EQUAL_HEX32(0xf0d008, p.src);
  TEST_ASSERT_EQUAL_HEX32(0xa831e5, p.dst[0]);
  TEST_ASSERT_EQUAL(1, p.channel);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdDown, elero::command_of(p));
  TEST_ASSERT_EQUAL(0, host->frames.size());  // waits for the blind

  em->on_packet(status_packet(0xa831e5, stick::kStMovingDown), 100);
  TEST_ASSERT_EQUAL(1, host->frames.size());
  uint8_t ack[8];
  stick::build_ack(stick::channel_bit(1), stick::kStMovingDown, ack);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(ack, host->frames[0].data(), 7);
}

void test_counter_increments_and_persists() {
  uint8_t c0 = em->config().counter;
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(1), elero::kCmdUp, f), 0);
  TEST_ASSERT_EQUAL(c0 + 1, em->config().counter);
  TEST_ASSERT_EQUAL(c0 + 1, store->saved.counter);
}

void test_resend_then_timeout_reply() {
  uint8_t f[8];
  frame_in(f, stick::build_info(stick::channel_bit(1), f), 0);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  em->tick(300);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  em->tick(550);
  TEST_ASSERT_EQUAL(2, radio->sent.size());
  em->tick(1050);
  TEST_ASSERT_EQUAL(3, radio->sent.size());
  em->tick(1400);
  TEST_ASSERT_EQUAL(0, host->frames.size());
  em->tick(1550);
  TEST_ASSERT_EQUAL(1, host->frames.size());
  TEST_ASSERT_EQUAL_HEX8(stick::kEasyAck, host->frames[0][2]);
  TEST_ASSERT_EQUAL_HEX8(stick::kStNoInfo, host->frames[0][5]);
  em->tick(5000);
  TEST_ASSERT_EQUAL(1, host->frames.size());
}

void test_unconfigured_channel_answers_immediately() {
  uint8_t f[8];
  frame_in(f, stick::build_info(stick::channel_bit(9), f), 0);
  TEST_ASSERT_EQUAL(0, radio->sent.size());
  TEST_ASSERT_EQUAL(1, host->frames.size());
  TEST_ASSERT_EQUAL_HEX8(0x01, host->frames[0][3]);  // channel 9 -> hi byte bit 0
}

void test_group_channel_options() {
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(3), elero::kCmdStop, f), 0);
  elero::Packet p;
  TEST_ASSERT_TRUE(elero::parse(radio->sent[0].data(), radio->sent[0].size(), &p));
  TEST_ASSERT_EQUAL(2, p.num_dst);
  TEST_ASSERT_EQUAL_HEX32(0x222222, p.dst[1]);
  TEST_ASSERT_EQUAL(7, p.channel);
  TEST_ASSERT_EQUAL_HEX8(0x0b, p.hop);
  // Status of either blind answers the channel.
  em->on_packet(status_packet(0x222222, stick::kStStopped), 50);
  TEST_ASSERT_EQUAL(1, host->frames.size());
}

void test_learn_clones_old_stick_packets() {
  em->on_text("FACTORY", 0);
  em->on_text("LEARN ANY", 0);
  elero::Packet p;
  p.counter = 0x40;
  p.channel = 2;
  p.src = 0x908bef;
  p.num_dst = 1;
  p.dst[0] = 0xe039c9;
  p.pck_inf1 = 0x6a;
  p.hop = 0x0a;
  p.crc_ok = true;
  em->on_packet(p, 0);
  const emu::Config &c = em->config();
  TEST_ASSERT_EQUAL_HEX32(0x908bef, c.remote_addr);
  TEST_ASSERT_EQUAL(1, c.ch[1].used);
  TEST_ASSERT_EQUAL_HEX32(0xe039c9, c.ch[1].dst[0]);
  TEST_ASSERT_EQUAL(0x41, c.counter);
  // Same packet again must not create a second channel.
  em->on_packet(p, 10);
  int used = 0;
  for (auto &ch : c.ch) used += ch.used;
  TEST_ASSERT_EQUAL(1, used);
}

void test_console_send_answers_as_text() {
  em->on_text("SEND 1 UP", 0);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  em->on_packet(status_packet(0xa831e5, stick::kStMovingUp), 10);
  TEST_ASSERT_EQUAL(0, host->frames.size());
  TEST_ASSERT_EQUAL_STRING("# STATUS ch=1 status=0A", host->lines.back().c_str());
}

void test_console_errors() {
  em->on_text("CH 16 123456", 0);
  TEST_ASSERT_EQUAL_STRING("# ERR channel 1..15", host->lines.back().c_str());
  em->on_text("CH 2 zz", 0);
  TEST_ASSERT_EQUAL_STRING("# ERR destination", host->lines.back().c_str());
  em->on_text("BOGUS", 0);
  TEST_ASSERT_EQUAL_STRING("# ERR unknown command, try $HELP", host->lines.back().c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_easy_check_reports_configured_channels);
  RUN_TEST(test_easy_send_transmits_and_acks_with_blind_status);
  RUN_TEST(test_counter_increments_and_persists);
  RUN_TEST(test_resend_then_timeout_reply);
  RUN_TEST(test_unconfigured_channel_answers_immediately);
  RUN_TEST(test_group_channel_options);
  RUN_TEST(test_learn_clones_old_stick_packets);
  RUN_TEST(test_console_send_answers_as_text);
  RUN_TEST(test_console_errors);
  return UNITY_END();
}
