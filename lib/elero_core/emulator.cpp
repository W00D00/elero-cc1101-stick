#include "emulator.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace emu {

namespace {

struct CmdName {
  const char *name;
  uint8_t code;
};

const CmdName kCmdNames[] = {
    {"CHECK", elero::kCmdCheck}, {"STOP", elero::kCmdStop},
    {"UP", elero::kCmdUp},       {"TILT", elero::kCmdTilt},
    {"DOWN", elero::kCmdDown},   {"INT", elero::kCmdIntermediate},
};

bool parse_hex(const char *s, uint32_t *out) {
  if (!s || !*s) return false;
  char *end = nullptr;
  unsigned long v = strtoul(s, &end, 16);
  if (*end != 0) return false;
  *out = (uint32_t)v;
  return true;
}

bool parse_dec(const char *s, uint32_t *out) {
  if (!s || !*s) return false;
  char *end = nullptr;
  unsigned long v = strtoul(s, &end, 10);
  if (*end != 0) return false;
  *out = (uint32_t)v;
  return true;
}

void upcase(char *s) {
  for (; *s; s++) *s = (char)toupper((unsigned char)*s);
}

}  // namespace

void Emulator::begin() {
  Config loaded;
  if (store_ && store_->load(&loaded) && loaded.magic == Config::kMagic) {
    cfg_ = loaded;
  }
  if (radio_) radio_->set_frequency(cfg_.freq);
}

uint16_t Emulator::learned_mask() const {
  uint16_t m = 0;
  for (uint8_t i = 0; i < stick::kMaxChannels; i++) {
    if (cfg_.ch[i].used) m |= stick::channel_bit(i + 1);
  }
  return m;
}

void Emulator::printf_line(const char *fmt, ...) {
  char buf[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  host_->print(buf);
}

uint32_t Emulator::own_address() const {
  return cfg_.remote_addr ? cfg_.remote_addr : default_addr_;
}

bool Emulator::send_packet(elero::Packet &p, uint8_t command, uint8_t packets, uint32_t gap_ms,
                           bool force) {
  p.counter = cfg_.counter;
  uint8_t buf[elero::kFifoSize];
  size_t n = elero::build_command(p, command, buf, sizeof(buf));
  if (n == 0) return false;

  // Counter 0 is never used by Elero devices: wrap 0xFF -> 0x01.
  cfg_.counter = cfg_.counter == 0xFF ? 1 : (uint8_t)(cfg_.counter + 1);
  save();

  const bool ok = radio_->send(buf, n, packets, gap_ms, force);
  if (sniff_) {
    printf_line("# TX typ=%02X cnt=%u chl=%u src=%06lX dst=%06lX cmd=%02X%s", p.pck_inf1,
                p.counter, p.channel, (unsigned long)p.src, (unsigned long)p.dst[0], command,
                ok ? "" : " BUSY");
  }
  return ok;
}

bool Emulator::transmit(uint8_t channel, uint8_t command, uint32_t now_ms, bool force) {
  const ChannelCfg &c = cfg_.ch[channel - 1];
  elero::Packet p;
  p.pck_inf1 = c.pck_inf1;
  p.pck_inf2 = c.pck_inf2;
  p.hop = c.hop;
  p.channel = c.rf_channel;
  p.src = c.src ? c.src : cfg_.remote_addr;
  p.num_dst = c.num_dst;
  for (uint8_t i = 0; i < c.num_dst; i++) p.dst[i] = c.dst[i];
  p.payload_plain[0] = c.payload1;
  p.payload_plain[1] = c.payload2;

  Retry &r = retry_[channel - 1];
  Motion &m = motion_[channel - 1];
  if (command != elero::kCmdCheck) {
    m.last_cmd = command;
    m.last_cmd_ms = now_ms;
  }
  if (send_packet(p, command, kAirRepeats, kAirGapMs, force)) {
    r.waiting = false;
    r.attempts = 0;
    return true;
  }
  // Radio busy: try again a little later, doubling the wait each time.
  if (r.attempts < kTxRetries) {
    r.attempts++;
    uint32_t wait = kTxBackoffMs << (r.attempts - 1);
    if (wait > kTxBackoffMaxMs) wait = kTxBackoffMaxMs;
    r.waiting = true;
    r.command = command;
    r.at_ms = now_ms + wait;
  } else {
    r.waiting = false;
    r.attempts = 0;
  }
  return false;
}

void Emulator::reply(uint8_t channel, uint8_t status) {
  if (pending_[channel - 1].to_console) {
    pending_[channel - 1].to_console = false;
    printf_line("# STATUS ch=%u status=%02X", channel, status);
    return;
  }
  uint8_t out[8];
  size_t n = stick::build_ack(stick::channel_bit(channel), status, out);
  host_->write(out, n);
}

void Emulator::start(uint16_t mask, uint8_t command, uint32_t now_ms, bool to_console) {
  // A new request for a channel replaces one still waiting for its status:
  // the host talks to the stick strictly request/response.
  for (uint8_t ch = 1; ch <= stick::kMaxChannels; ch++) {
    const uint16_t bit = stick::channel_bit(ch);
    if (!(mask & bit)) continue;
    pending_[ch - 1].to_console = to_console;
    if (!cfg_.ch[ch - 1].used) {
      reply(ch, stick::kStNoInfo);
      continue;
    }
    pending_[ch - 1].command = command;
    pending_[ch - 1].started_ms = now_ms;
    pending_[ch - 1].sends = 1;
    pending_mask_ |= bit;
    retry_[ch - 1] = Retry();
    transmit(ch, command, now_ms);
  }
}

void Emulator::on_frame(const stick::Frame &f, uint32_t now_ms) {
  switch (f.cmd) {
    case stick::kEasyCheck: {
      uint8_t out[8];
      size_t n = stick::build_confirm(learned_mask(), out);
      host_->write(out, n);
      break;
    }
    case stick::kEasySend:
      if (f.data_len >= 3) start(f.mask(), f.data[2], now_ms);
      break;
    case stick::kEasyInfo:
      if (f.data_len >= 2) start(f.mask(), elero::kCmdCheck, now_ms);
      break;
    default:
      break;  // unknown commands are ignored, like the original stick
  }
}

bool Emulator::channel_matches(const ChannelCfg &c, const elero::Packet &p) const {
  if (elero::uses_long_address(c.pck_inf1)) {
    for (uint8_t i = 0; i < c.num_dst; i++) {
      if (c.dst[i] == p.src) return true;
    }
    return false;
  }
  // Button-style channel (made by $PAIR without a known blind address): the
  // blind answers to our address; use the radio channel byte to tell
  // channels apart.
  const uint32_t src = c.src ? c.src : cfg_.remote_addr;
  return p.num_dst >= 1 && p.dst[0] == src && p.channel == c.rf_channel;
}

void Emulator::on_status(uint8_t ch, uint8_t status, uint32_t now_ms) {
  ChannelCfg &c = cfg_.ch[ch - 1];
  Motion &m = motion_[ch - 1];
  if (elero::is_moving_state(status)) {
    // Late "moving" echo right after we stopped the blind: ignore it.
    if (m.last_cmd == elero::kCmdStop && now_ms - m.last_cmd_ms < kStopCooldownMs) return;
    if (!m.active) {
      m.active = true;
      m.started_ms = now_ms;
    }
    m.next_ms = now_ms + kPollMovingMs;
  } else {
    m.active = false;
  }
  c.last_status = status;
  const uint16_t bit = stick::channel_bit(ch);
  if (pending_mask_ & bit) {
    pending_mask_ &= (uint16_t)~bit;
    retry_[ch - 1] = Retry();
    reply(ch, status);
  }
}

void Emulator::on_packet(const elero::Packet &p, uint32_t now_ms) {
  if (sniff_) {
    printf_line(
        "# RX cnt=%u typ=%02X typ2=%02X hop=%02X chl=%u src=%06lX bwd=%06lX fwd=%06lX "
        "#dst=%u dst=%06lX pl=%02X%02X dec=%02X %02X %02X %02X %02X %02X %02X %02X "
        "rssi=%d lqi=%u crc=%u",
        p.counter, p.pck_inf1, p.pck_inf2, p.hop, p.channel, (unsigned long)p.src,
        (unsigned long)p.bwd, (unsigned long)p.fwd, p.num_dst, (unsigned long)p.dst[0],
        p.payload_plain[0], p.payload_plain[1], p.payload[0], p.payload[1], p.payload[2],
        p.payload[3], p.payload[4], p.payload[5], p.payload[6], p.payload[7], p.rssi_dbm, p.lqi,
        p.crc_ok ? 1 : 0);
  }
  if (!p.crc_ok) return;

  if (learning_ && elero::is_command_type(p.pck_inf1) && p.pck_inf1 != elero::kPckInfProgram &&
      (learn_src_ == 0 || p.src == learn_src_)) {
    learn_from(p);
    return;
  }

  if (!elero::is_status(p)) return;
  const uint8_t status = elero::status_of(p);

  if (pair_.channel && p.num_dst >= 1 && p.dst[0] == own_address() && pair_.blind != p.src) {
    pair_.blind = p.src;
    printf_line("# PAIR blind %06lX answered (status %02X)", (unsigned long)p.src, status);
  }

  for (uint8_t ch = 1; ch <= stick::kMaxChannels; ch++) {
    const ChannelCfg &c = cfg_.ch[ch - 1];
    if (c.used && channel_matches(c, p)) on_status(ch, status, now_ms);
  }
}

void Emulator::tick(uint32_t now_ms) {
  if (pair_.channel && now_ms - pair_.started_ms >= kPairTimeoutMs) {
    pair_ = Pair();
    host_->print("# PAIR timed out, start again with $PAIR <n>");
  }

  for (uint8_t ch = 1; ch <= stick::kMaxChannels; ch++) {
    const uint16_t bit = stick::channel_bit(ch);
    Retry &r = retry_[ch - 1];
    Motion &m = motion_[ch - 1];

    if (r.waiting && (int32_t)(now_ms - r.at_ms) >= 0) {
      // Last retry ignores "channel busy" so a noisy band can't block us.
      transmit(ch, r.command, now_ms, r.attempts >= kTxRetries);
    }

    if (pending_mask_ & bit) {
      Pending &pd = pending_[ch - 1];
      const uint32_t age = now_ms - pd.started_ms;
      if (age >= kGiveUpAfterMs) {
        pending_mask_ &= (uint16_t)~bit;
        reply(ch, cfg_.ch[ch - 1].last_status);
      } else if (pd.sends == 1 && age >= kResendAfterMs) {
        pd.sends++;
        if (!r.waiting) transmit(ch, pd.command, now_ms);
      } else if (pd.sends == 2 && age >= kCheckAfterMs) {
        // The command went out twice; now just ask where the blind is.
        pd.sends++;
        if (!r.waiting) transmit(ch, elero::kCmdCheck, now_ms);
      }
      continue;
    }

    if (m.active) {
      if (!cfg_.ch[ch - 1].used || now_ms - m.started_ms >= kPollMaxMs) {
        m.active = false;
      } else if (poll_ && !r.waiting && (int32_t)(now_ms - m.next_ms) >= 0) {
        m.next_ms = now_ms + kPollMovingMs;
        transmit(ch, elero::kCmdCheck, now_ms);
      }
    }
  }
}

// ---- Pairing ("learn-in") -------------------------------------------------
//
// Teaches a motor this stick's own address, the way a new hand remote is
// added: power the motor on (learn mode lasts a few minutes), send "P", then
// UP when the motor starts moving and DOWN when it moves again. The motor
// stops after DOWN when it has learned us.
//
// Packet format (0x70 / command 0x80, then 0x44 button packets, typ2 0x10,
// hop 0, 1-byte channel selector, prefix 00 03) as implemented by
// manuschillerdev/esphome-elero (MIT), which derived it from captured
// MonoTel / TempoTel / VarioTel remotes.

bool Emulator::pair_send(uint8_t pck_inf1, uint8_t command) {
  elero::Packet p;
  p.pck_inf1 = pck_inf1;
  p.pck_inf2 = 0x10;
  p.hop = 0x00;
  p.channel = pair_.channel;
  p.src = own_address();
  p.num_dst = 1;
  p.dst[0] = pair_.channel;
  p.payload_plain[0] = 0x00;
  p.payload_plain[1] = 0x03;
  // Forced: during pairing the user waits for the motor, a busy channel is
  // very unlikely and a silent refusal would be confusing.
  return send_packet(p, command, kPairPackets, kPairGapMs, true);
}

void Emulator::pair_finish() {
  const uint8_t n = pair_.channel;
  ChannelCfg c;
  c.used = 1;
  c.rf_channel = n;
  if (pair_.blind) {
    // The motor answered: use targeted commands, like the original stick.
    c.num_dst = 1;
    c.dst[0] = pair_.blind;
  } else {
    // No answer heard: send remote-style button packets to the channel.
    c.pck_inf1 = elero::kPckInfButton;
    c.pck_inf2 = 0x10;
    c.hop = 0x00;
    c.payload2 = 0x03;
    c.num_dst = 1;
    c.dst[0] = n;
  }
  cfg_.ch[n - 1] = c;
  if (cfg_.remote_addr == 0) cfg_.remote_addr = own_address();
  save();
  printf_line("# PAIR done: channel %u%s", n,
              pair_.blind ? "" : " (no answer from the motor heard, using button packets)");
  print_channel(n);
  host_->print("# If the motor stopped after DOWN it has learned this stick. Test: $SEND n UP");
  pair_ = Pair();
}

void Emulator::pair_command(int argc, char **argv, uint32_t now_ms) {
  if (argc != 2) return host_->print("# ERR usage: $PAIR <n>|UP|DOWN|OFF");
  const char *arg = argv[1];
  if (!strcmp(arg, "OFF")) {
    pair_ = Pair();
    return host_->print("# PAIR OFF");
  }
  if (!strcmp(arg, "UP") || !strcmp(arg, "DOWN")) {
    const bool up = !strcmp(arg, "UP");
    if (!pair_.channel) return host_->print("# ERR start with $PAIR <n>");
    if (up != (pair_.step == PairStep::WaitUp))
      return host_->print(up ? "# ERR next step is $PAIR DOWN" : "# ERR next step is $PAIR UP");
    if (!pair_send(elero::kPckInfButton, up ? elero::kCmdUp : elero::kCmdDown))
      return host_->print("# ERR radio did not send, try again");
    if (up) {
      pair_.step = PairStep::WaitDown;
      return host_->print("# PAIR UP sent. When the motor moves again: $PAIR DOWN");
    }
    return pair_finish();
  }
  uint32_t n;
  if (!parse_dec(arg, &n) || n < 1 || n > stick::kMaxChannels)
    return host_->print("# ERR channel 1..15");
  if (own_address() == 0) return host_->print("# ERR set an address first: $ADDR <hex6>");
  pair_ = Pair();
  pair_.channel = (uint8_t)n;
  pair_.started_ms = now_ms;
  if (!pair_send(elero::kPckInfProgram, elero::kCmdProgram)) {
    pair_ = Pair();
    return host_->print("# ERR radio did not send, try again");
  }
  printf_line("# PAIR P sent for channel %u from %06lX.", (unsigned)n,
              (unsigned long)own_address());
  host_->print("# When the motor starts moving (or clicks): $PAIR UP");
}

void Emulator::learn_from(const elero::Packet &p) {
  uint8_t n = (p.channel >= 1 && p.channel <= stick::kMaxChannels) ? p.channel : 0;
  // Already known destination set? then just report it.
  for (uint8_t i = 0; i < stick::kMaxChannels; i++) {
    const ChannelCfg &c = cfg_.ch[i];
    if (c.used && c.rf_channel == p.channel && c.num_dst == p.num_dst && c.dst[0] == p.dst[0] &&
        (c.src ? c.src : cfg_.remote_addr) == p.src) {
      return;
    }
  }
  if (n == 0 || cfg_.ch[n - 1].used) {
    n = 0;
    for (uint8_t i = 0; i < stick::kMaxChannels && !n; i++) {
      if (!cfg_.ch[i].used) n = i + 1;
    }
  }
  if (n == 0) {
    host_->print("# LEARN: all 15 channels are in use");
    return;
  }
  if (cfg_.remote_addr == 0) cfg_.remote_addr = p.src;

  ChannelCfg &c = cfg_.ch[n - 1];
  c = ChannelCfg();
  c.used = 1;
  c.rf_channel = p.channel;
  c.src = (p.src == cfg_.remote_addr) ? 0 : p.src;
  c.num_dst = p.num_dst > kMaxDstPerChannel ? kMaxDstPerChannel : p.num_dst;
  for (uint8_t i = 0; i < c.num_dst; i++) c.dst[i] = p.dst[i];
  c.pck_inf1 = p.pck_inf1;
  c.pck_inf2 = p.pck_inf2;
  c.hop = p.hop;
  c.payload1 = p.payload_plain[0];
  c.payload2 = p.payload_plain[1];
  // Keep our counter ahead of the device we are cloning.
  if ((uint8_t)(p.counter - cfg_.counter) < 0x80) cfg_.counter = (uint8_t)(p.counter + 1);
  if (cfg_.counter == 0) cfg_.counter = 1;
  save();
  printf_line("# LEARNED channel %u", n);
  print_channel(n);
}

void Emulator::print_channel(uint8_t n) {
  const ChannelCfg &c = cfg_.ch[n - 1];
  if (!c.used) {
    printf_line("CH %u -", n);
    return;
  }
  char dsts[48] = {0};
  size_t pos = 0;
  for (uint8_t i = 0; i < c.num_dst; i++) {
    pos += (size_t)snprintf(dsts + pos, sizeof(dsts) - pos, "%s%06lX", i ? "," : "",
                            (unsigned long)c.dst[i]);
  }
  printf_line("CH %u %s rf=%u src=%06lX pi1=%02X pi2=%02X hop=%02X p1=%02X p2=%02X status=%02X", n,
              dsts, c.rf_channel, (unsigned long)(c.src ? c.src : cfg_.remote_addr), c.pck_inf1,
              c.pck_inf2, c.hop, c.payload1, c.payload2, c.last_status);
}

void Emulator::on_text(const char *line_in, uint32_t now_ms) {
  char line[96];
  strncpy(line, line_in, sizeof(line) - 1);
  line[sizeof(line) - 1] = 0;
  upcase(line);

  char *argv[12] = {nullptr};
  int argc = 0;
  for (char *tok = strtok(line, " \t"); tok && argc < 12; tok = strtok(nullptr, " \t")) {
    argv[argc++] = tok;
  }
  if (argc == 0) return;
  const char *cmd = argv[0];

  if (!strcmp(cmd, "HELP")) {
    host_->print("# $INFO | $RADIO | $LIST | $ADDR <hex6> | $CH <n> <dst>[,<dst>..] [RF=n]");
    host_->print("#   [SRC=hex6] [PI1=hh] [PI2=hh] [HOP=hh] [P1=hh] [P2=hh] | $DEL <n>");
    host_->print("# $LEARN <src-hex6>|ANY|OFF | $PAIR <n>|UP|DOWN|OFF | $SNIFF ON|OFF");
    host_->print("# $POLL ON|OFF | $FREQ <f2> <f1> <f0>");
    host_->print("# $SEND <n> UP|DOWN|STOP|TILT|INT|CHECK | $FACTORY");
  } else if (!strcmp(cmd, "INFO")) {
    printf_line(
        "# elero-cc1101-stick %s addr=%06lX cnt=%u freq=%02X%02X%02X sniff=%u learn=%u "
        "poll=%u pair=%u",
        kVersion, (unsigned long)cfg_.remote_addr, cfg_.counter, cfg_.freq[0], cfg_.freq[1],
        cfg_.freq[2], sniff_, learning_, poll_, pair_.channel);
  } else if (!strcmp(cmd, "LIST")) {
    for (uint8_t n = 1; n <= stick::kMaxChannels; n++) print_channel(n);
  } else if (!strcmp(cmd, "ADDR") && argc == 2) {
    uint32_t a;
    if (!parse_hex(argv[1], &a) || a > 0xFFFFFF) return host_->print("# ERR address");
    cfg_.remote_addr = a;
    save();
    host_->print("# OK");
  } else if (!strcmp(cmd, "CH") && argc >= 3) {
    uint32_t n;
    if (!parse_dec(argv[1], &n) || n < 1 || n > stick::kMaxChannels)
      return host_->print("# ERR channel 1..15");
    ChannelCfg c;
    c.used = 1;
    c.rf_channel = (uint8_t)n;
    char *save_ptr = nullptr;
    for (char *d = strtok_r(argv[2], ",", &save_ptr); d && c.num_dst < kMaxDstPerChannel;
         d = strtok_r(nullptr, ",", &save_ptr)) {
      uint32_t a;
      if (!parse_hex(d, &a) || a > 0xFFFFFF) return host_->print("# ERR destination");
      c.dst[c.num_dst++] = a;
    }
    for (int i = 3; i < argc; i++) {
      char *eq = strchr(argv[i], '=');
      if (!eq) return host_->print("# ERR option");
      *eq = 0;
      uint32_t v;
      const char *k = argv[i];
      bool ok = !strcmp(k, "RF") ? parse_dec(eq + 1, &v) : parse_hex(eq + 1, &v);
      if (!ok) return host_->print("# ERR value");
      if (!strcmp(k, "RF")) c.rf_channel = (uint8_t)v;
      else if (!strcmp(k, "SRC")) c.src = v & 0xFFFFFF;
      else if (!strcmp(k, "PI1")) c.pck_inf1 = (uint8_t)v;
      else if (!strcmp(k, "PI2")) c.pck_inf2 = (uint8_t)v;
      else if (!strcmp(k, "HOP")) c.hop = (uint8_t)v;
      else if (!strcmp(k, "P1")) c.payload1 = (uint8_t)v;
      else if (!strcmp(k, "P2")) c.payload2 = (uint8_t)v;
      else return host_->print("# ERR option");
    }
      cfg_.ch[n - 1] = c;
    save();
    print_channel((uint8_t)n);
  } else if (!strcmp(cmd, "DEL") && argc == 2) {
    uint32_t n;
    if (!parse_dec(argv[1], &n) || n < 1 || n > stick::kMaxChannels)
      return host_->print("# ERR channel 1..15");
    cfg_.ch[n - 1] = ChannelCfg();
    save();
    host_->print("# OK");
  } else if (!strcmp(cmd, "LEARN") && argc == 2) {
    if (!strcmp(argv[1], "OFF")) {
      learning_ = false;
    } else if (!strcmp(argv[1], "ANY")) {
      learning_ = true;
      learn_src_ = 0;
    } else {
      uint32_t a;
      if (!parse_hex(argv[1], &a)) return host_->print("# ERR address");
      learning_ = true;
      learn_src_ = a;
    }
    host_->print(learning_ ? "# LEARN ON: press the buttons on the old stick/remote" : "# LEARN OFF");
  } else if (!strcmp(cmd, "PAIR")) {
    pair_command(argc, argv, now_ms);
  } else if (!strcmp(cmd, "POLL") && argc == 2) {
    poll_ = !strcmp(argv[1], "ON");
    host_->print(poll_ ? "# POLL ON" : "# POLL OFF");
  } else if (!strcmp(cmd, "SNIFF") && argc == 2) {
    sniff_ = !strcmp(argv[1], "ON");
    host_->print(sniff_ ? "# SNIFF ON" : "# SNIFF OFF");
  } else if (!strcmp(cmd, "FREQ") && argc == 4) {
    uint32_t f[3];
    for (int i = 0; i < 3; i++) {
      if (!parse_hex(argv[1 + i], &f[i]) || f[i] > 0xFF) return host_->print("# ERR freq");
    }
    for (int i = 0; i < 3; i++) cfg_.freq[i] = (uint8_t)f[i];
    radio_->set_frequency(cfg_.freq);
    save();
    host_->print("# OK");
  } else if (!strcmp(cmd, "SEND") && argc == 3) {
    uint32_t n;
    if (!parse_dec(argv[1], &n) || n < 1 || n > stick::kMaxChannels || !cfg_.ch[n - 1].used)
      return host_->print("# ERR channel not configured");
    for (const CmdName &c : kCmdNames) {
      if (!strcmp(argv[2], c.name)) {
        start(stick::channel_bit((uint8_t)n), c.code, now_ms, true);
        return host_->print("# SENT");
      }
    }
    host_->print("# ERR command");
  } else if (!strcmp(cmd, "FACTORY")) {
    cfg_ = Config();
    for (uint8_t i = 0; i < stick::kMaxChannels; i++) motion_[i] = Motion();
    pair_ = Pair();
    save();
    radio_->set_frequency(cfg_.freq);
    host_->print("# OK factory defaults");
  } else {
    host_->print("# ERR unknown command, try $HELP");
  }
}

}  // namespace emu
