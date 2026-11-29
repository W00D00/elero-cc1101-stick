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

bool Emulator::transmit(uint8_t channel, uint8_t command) {
  const ChannelCfg &c = cfg_.ch[channel - 1];
  elero::Packet p;
  p.counter = cfg_.counter;
  p.pck_inf1 = c.pck_inf1;
  p.pck_inf2 = c.pck_inf2;
  p.hop = c.hop;
  p.channel = c.rf_channel;
  p.src = c.src ? c.src : cfg_.remote_addr;
  p.num_dst = c.num_dst;
  for (uint8_t i = 0; i < c.num_dst; i++) p.dst[i] = c.dst[i];
  p.payload_plain[0] = c.payload1;
  p.payload_plain[1] = c.payload2;

  uint8_t buf[elero::kFifoSize];
  size_t n = elero::build_command(p, command, buf, sizeof(buf));
  if (n == 0) return false;

  // Counter 0 is never used by Elero devices: wrap 0xFF -> 0x01.
  cfg_.counter = cfg_.counter == 0xFF ? 1 : (uint8_t)(cfg_.counter + 1);
  save();

  if (sniff_) {
    printf_line("# TX ch=%u cnt=%u src=%06lX dst=%06lX cmd=%02X", channel, p.counter,
                (unsigned long)p.src, (unsigned long)p.dst[0], command);
  }
  return radio_->send(buf, n, kAirRepeats);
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
    transmit(ch, command);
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

void Emulator::on_packet(const elero::Packet &p, uint32_t now_ms) {
  (void)now_ms;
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

  if (learning_ && !elero::is_status(p) && p.pck_inf1 > 0x60 &&
      (learn_src_ == 0 || p.src == learn_src_)) {
    learn_from(p);
    return;
  }

  if (!elero::is_status(p)) return;
  const uint8_t status = elero::status_of(p);
  for (uint8_t ch = 1; ch <= stick::kMaxChannels; ch++) {
    ChannelCfg &c = cfg_.ch[ch - 1];
    if (!c.used) continue;
    bool match = false;
    for (uint8_t i = 0; i < c.num_dst; i++) match |= (c.dst[i] == p.src);
    if (!match) continue;
    c.last_status = status;
    const uint16_t bit = stick::channel_bit(ch);
    if (pending_mask_ & bit) {
      pending_mask_ &= (uint16_t)~bit;
      reply(ch, status);
    }
  }
}

void Emulator::tick(uint32_t now_ms) {
  if (!pending_mask_) return;
  for (uint8_t ch = 1; ch <= stick::kMaxChannels; ch++) {
    const uint16_t bit = stick::channel_bit(ch);
    if (!(pending_mask_ & bit)) continue;
    Pending &pd = pending_[ch - 1];
    const uint32_t age = now_ms - pd.started_ms;
    if (age >= kGiveUpAfterMs) {
      pending_mask_ &= (uint16_t)~bit;
      reply(ch, cfg_.ch[ch - 1].last_status);
    } else if (age >= (uint32_t)kResendAfterMs * pd.sends) {
      pd.sends++;
      transmit(ch, pd.command);
    }
  }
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
    host_->print("# $INFO | $LIST | $ADDR <hex6> | $CH <n> <dst>[,<dst>..] [RF=n] [SRC=hex]");
    host_->print("#   [PI1=hh] [PI2=hh] [HOP=hh] [P1=hh] [P2=hh] | $DEL <n>");
    host_->print("# $LEARN <src-hex6>|ANY|OFF | $SNIFF ON|OFF | $FREQ <f2> <f1> <f0>");
    host_->print("# $SEND <n> UP|DOWN|STOP|TILT|INT|CHECK | $FACTORY");
  } else if (!strcmp(cmd, "INFO")) {
    printf_line("# elero-cc1101-stick %s addr=%06lX cnt=%u freq=%02X%02X%02X sniff=%u learn=%u",
                kVersion, (unsigned long)cfg_.remote_addr, cfg_.counter, cfg_.freq[0],
                cfg_.freq[1], cfg_.freq[2], sniff_, learning_);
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
    save();
    radio_->set_frequency(cfg_.freq);
    host_->print("# OK factory defaults");
  } else {
    host_->print("# ERR unknown command, try $HELP");
  }
}

}  // namespace emu
