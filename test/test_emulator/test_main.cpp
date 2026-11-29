// Host-side tests of the stick emulator logic with a fake radio.
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "emulator.h"

struct FakeRadio : emu::Radio {
  std::vector<std::vector<uint8_t>> sent;
  std::vector<bool> forced;
  std::vector<uint8_t> repeats;
  int busy = 0;     // refuse this many non-forced sends
  int refused = 0;
  bool send(const uint8_t *b, size_t n, uint8_t r, uint32_t, bool force) override {
    if (busy > 0 && !force) {
      busy--;
      refused++;
      return false;
    }
    sent.emplace_back(b, b + n);
    forced.push_back(force);
    repeats.push_back(r);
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

static elero::Packet sent_packet(size_t i) {
  elero::Packet p;
  TEST_ASSERT_TRUE(elero::parse(radio->sent.at(i).data(), radio->sent.at(i).size(), &p));
  return p;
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

void test_resend_then_check_then_timeout_reply() {
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(1), elero::kCmdDown, f), 0);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  em->tick(300);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  em->tick(550);
  TEST_ASSERT_EQUAL(2, radio->sent.size());
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdDown, elero::command_of(sent_packet(1)));
  em->tick(1050);
  TEST_ASSERT_EQUAL(3, radio->sent.size());
  // After two tries of the command, the stick only asks for the status.
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdCheck, elero::command_of(sent_packet(2)));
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


void test_busy_radio_retries_with_backoff_then_forces() {
  radio->busy = 10;  // band always busy
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(1), elero::kCmdUp, f), 0);
  TEST_ASSERT_EQUAL(0, radio->sent.size());
  em->tick(5);
  TEST_ASSERT_EQUAL(1, radio->refused);  // not yet: first retry after 10 ms
  em->tick(10);
  TEST_ASSERT_EQUAL(2, radio->refused);
  em->tick(25);
  TEST_ASSERT_EQUAL(2, radio->refused);  // second retry after 20 more ms
  em->tick(30);
  TEST_ASSERT_EQUAL(3, radio->refused);
  em->tick(70);                           // third (last) retry is forced
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  TEST_ASSERT_TRUE(radio->forced[0]);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdUp, elero::command_of(sent_packet(0)));
}

void test_busy_radio_recovers_without_force() {
  radio->busy = 1;
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(1), elero::kCmdUp, f), 0);
  em->tick(10);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  TEST_ASSERT_FALSE(radio->forced[0]);
}

void test_polls_while_moving_until_stopped() {
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(1), elero::kCmdDown, f), 0);
  em->on_packet(status_packet(0xa831e5, stick::kStMovingDown), 100);
  TEST_ASSERT_EQUAL(1, host->frames.size());
  em->tick(1000);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  em->tick(2100);  // 2 s after the "moving" report
  TEST_ASSERT_EQUAL(2, radio->sent.size());
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdCheck, elero::command_of(sent_packet(1)));
  TEST_ASSERT_EQUAL(1, host->frames.size());  // background poll: nothing to the host
  em->on_packet(status_packet(0xa831e5, stick::kStBottom), 2150);
  TEST_ASSERT_EQUAL_HEX8(stick::kStBottom, em->config().ch[0].last_status);
  em->tick(6000);
  TEST_ASSERT_EQUAL(2, radio->sent.size());  // stopped: no more polls
  TEST_ASSERT_EQUAL(1, host->frames.size());
}

void test_poll_off_and_poll_limit() {
  em->on_text("POLL OFF", 0);
  em->on_packet(status_packet(0xa831e5, stick::kStMovingUp), 0);
  em->tick(2500);
  TEST_ASSERT_EQUAL(0, radio->sent.size());
  em->on_text("POLL ON", 0);
  em->on_packet(status_packet(0xa831e5, stick::kStMovingUp), 3000);
  // The blind never reports again: poll every 2 s for 2 minutes, then give up.
  for (uint32_t t = 3000; t <= 3000 + 130000; t += 100) em->tick(t);
  const size_t n = radio->sent.size();
  TEST_ASSERT_TRUE(n >= 58 && n <= 60);
}

void test_ignores_moving_echo_after_stop() {
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(1), elero::kCmdStop, f), 0);
  em->on_packet(status_packet(0xa831e5, stick::kStMovingUp), 100);  // late echo
  TEST_ASSERT_EQUAL(0, host->frames.size());
  em->on_packet(status_packet(0xa831e5, stick::kStStopped), 200);
  TEST_ASSERT_EQUAL(1, host->frames.size());
  TEST_ASSERT_EQUAL_HEX8(stick::kStStopped, host->frames[0][5]);
  em->tick(5000);
  TEST_ASSERT_EQUAL(1, radio->sent.size());  // the echo did not start polling
}

void test_pair_with_answering_motor() {
  em->on_text("PAIR 5", 0);
  TEST_ASSERT_EQUAL(1, radio->sent.size());
  TEST_ASSERT_EQUAL(emu::Emulator::kPairPackets, radio->repeats[0]);
  elero::Packet p = sent_packet(0);
  TEST_ASSERT_EQUAL_HEX8(0x70, p.pck_inf1);
  TEST_ASSERT_EQUAL_HEX8(0x10, p.pck_inf2);
  TEST_ASSERT_EQUAL_HEX8(0x00, p.hop);
  TEST_ASSERT_EQUAL(5, p.channel);
  TEST_ASSERT_EQUAL_HEX32(5, p.dst[0]);
  TEST_ASSERT_EQUAL_HEX32(0xf0d008, p.src);
  TEST_ASSERT_EQUAL_HEX8(0x03, p.payload_plain[1]);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdProgram, elero::command_of(p));

  em->on_text("PAIR DOWN", 10);
  TEST_ASSERT_EQUAL_STRING("# ERR next step is $PAIR UP", host->lines.back().c_str());
  em->on_text("PAIR UP", 1000);
  p = sent_packet(1);
  TEST_ASSERT_EQUAL_HEX8(0x44, p.pck_inf1);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdUp, elero::command_of(p));
  em->on_packet(status_packet(0xb0b0b0, stick::kStMovingUp), 1100);  // motor answers us
  em->on_text("PAIR DOWN", 2000);
  TEST_ASSERT_EQUAL_HEX8(elero::kCmdDown, elero::command_of(sent_packet(2)));
  TEST_ASSERT_FALSE(em->pairing());
  const emu::ChannelCfg &c = em->config().ch[4];
  TEST_ASSERT_EQUAL(1, c.used);
  TEST_ASSERT_EQUAL_HEX8(0x6a, c.pck_inf1);  // targeted, like the original stick
  TEST_ASSERT_EQUAL_HEX32(0xb0b0b0, c.dst[0]);
  em->on_text("SEND 5 UP", 3000);
  p = sent_packet(3);
  TEST_ASSERT_EQUAL_HEX32(0xb0b0b0, p.dst[0]);
  TEST_ASSERT_EQUAL(5, p.channel);
}

void test_pair_without_answer_makes_button_channel() {
  em->on_text("FACTORY", 0);
  em->set_default_address(0x0a0b0c);
  em->on_text("PAIR 2", 0);
  TEST_ASSERT_EQUAL_HEX32(0x0a0b0c, sent_packet(0).src);
  em->on_text("PAIR UP", 100);
  em->on_text("PAIR DOWN", 200);
  const emu::ChannelCfg &c = em->config().ch[1];
  TEST_ASSERT_EQUAL(1, c.used);
  TEST_ASSERT_EQUAL_HEX8(0x44, c.pck_inf1);
  TEST_ASSERT_EQUAL_HEX32(0x0a0b0c, em->config().remote_addr);
  uint8_t f[8];
  frame_in(f, stick::build_send(stick::channel_bit(2), elero::kCmdDown, f), 300);
  elero::Packet p = sent_packet(3);
  TEST_ASSERT_EQUAL_HEX8(0x44, p.pck_inf1);
  TEST_ASSERT_EQUAL_HEX32(2, p.dst[0]);
  // A status addressed to us on radio channel 2 answers the request.
  elero::Packet st = status_packet(0xc0c0c0, stick::kStMovingDown);
  st.dst[0] = 0x0a0b0c;
  st.channel = 2;
  em->on_packet(st, 400);
  TEST_ASSERT_EQUAL(1, host->frames.size());
  TEST_ASSERT_EQUAL_HEX8(stick::kStMovingDown, host->frames[0][5]);
}

void test_pair_times_out() {
  em->on_text("PAIR 4", 0);
  TEST_ASSERT_TRUE(em->pairing());
  em->tick(emu::Emulator::kPairTimeoutMs + 1);
  TEST_ASSERT_FALSE(em->pairing());
}

void test_learn_from_hand_remote_button_packet() {
  em->on_text("FACTORY", 0);
  em->on_text("LEARN ANY", 0);
  elero::Packet p;
  p.counter = 9;
  p.pck_inf1 = 0x44;
  p.pck_inf2 = 0x12;
  p.hop = 0x00;
  p.channel = 0x11;
  p.src = 0x1a010d;
  p.num_dst = 1;
  p.dst[0] = 0x11;
  p.payload_plain[1] = 0x03;
  p.crc_ok = true;
  em->on_packet(p, 0);
  const emu::ChannelCfg *found = nullptr;
  for (auto &c : em->config().ch) if (c.used) found = &c;
  TEST_ASSERT_NOT_NULL(found);
  TEST_ASSERT_EQUAL_HEX8(0x44, found->pck_inf1);
  TEST_ASSERT_EQUAL_HEX32(0x11, found->dst[0]);
  TEST_ASSERT_EQUAL_HEX8(0x03, found->payload2);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_easy_check_reports_configured_channels);
  RUN_TEST(test_easy_send_transmits_and_acks_with_blind_status);
  RUN_TEST(test_counter_increments_and_persists);
  RUN_TEST(test_resend_then_check_then_timeout_reply);
  RUN_TEST(test_unconfigured_channel_answers_immediately);
  RUN_TEST(test_group_channel_options);
  RUN_TEST(test_learn_clones_old_stick_packets);
  RUN_TEST(test_console_send_answers_as_text);
  RUN_TEST(test_console_errors);
  RUN_TEST(test_busy_radio_retries_with_backoff_then_forces);
  RUN_TEST(test_busy_radio_recovers_without_force);
  RUN_TEST(test_polls_while_moving_until_stopped);
  RUN_TEST(test_poll_off_and_poll_limit);
  RUN_TEST(test_ignores_moving_echo_after_stop);
  RUN_TEST(test_pair_with_answering_motor);
  RUN_TEST(test_pair_without_answer_makes_button_channel);
  RUN_TEST(test_pair_times_out);
  RUN_TEST(test_learn_from_hand_remote_button_packet);
  return UNITY_END();
}
