// Hardware-independent core of the Transmitter Stick emulator.
//
// It turns stick protocol frames from the host into Elero RF packets, turns
// blind status packets back into stick replies, and implements the '$' text
// console used for setup (channel table, learning, sniffing).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "elero_packet.h"
#include "stick_protocol.h"

namespace emu {

static const char kVersion[] = "0.1.0";
static const uint8_t kMaxDstPerChannel = 4;

struct ChannelCfg {
  uint8_t used = 0;
  uint8_t rf_channel = 0;      // "source group" byte sent on air
  uint32_t src = 0;            // 0 = use Config::remote_addr
  uint8_t num_dst = 0;
  uint32_t dst[kMaxDstPerChannel] = {0};
  uint8_t pck_inf1 = elero::kPckInfCommand;
  uint8_t pck_inf2 = 0x00;
  uint8_t hop = 0x0a;
  uint8_t payload1 = 0x00;
  uint8_t payload2 = 0x04;
  uint8_t last_status = stick::kStNoInfo;
};

struct Config {
  static const uint32_t kMagic = 0xE1E20001;
  uint32_t magic = kMagic;
  uint32_t remote_addr = 0;    // the address this "stick" uses on air
  uint8_t counter = 1;
  uint8_t freq[3] = {0x21, 0x71, 0x7a};  // FREQ2, FREQ1, FREQ0 (26 MHz xtal)
  ChannelCfg ch[stick::kMaxChannels];
};

// Implemented by the firmware (CC1101) and by the unit tests (fakes).
class Radio {
 public:
  virtual ~Radio() {}
  // Transmit one FIFO buffer `repeats` times. Returns false on failure.
  virtual bool send(const uint8_t *buf, size_t len, uint8_t repeats) = 0;
  virtual void set_frequency(const uint8_t freq[3]) = 0;
};

class Host {
 public:
  virtual ~Host() {}
  virtual void write(const uint8_t *buf, size_t len) = 0;  // binary to host
  virtual void print(const char *line) = 0;                // text line (adds newline)
};

class Store {
 public:
  virtual ~Store() {}
  virtual bool load(Config *cfg) = 0;
  virtual void save(const Config &cfg) = 0;
};

class Emulator {
 public:
  // Timing (ms)
  // The original W00D00/home-assistant-elero integration reads with a 2 s
  // serial timeout, so the final answer must arrive well before that.
  static const uint32_t kResendAfterMs = 500;
  static const uint32_t kGiveUpAfterMs = 1500;
  static const uint8_t kAirRepeats = 2;

  Emulator(Radio *radio, Host *host, Store *store) : radio_(radio), host_(host), store_(store) {}

  void begin();
  void on_frame(const stick::Frame &f, uint32_t now_ms);
  void on_text(const char *line, uint32_t now_ms);
  void on_packet(const elero::Packet &p, uint32_t now_ms);
  void tick(uint32_t now_ms);

  const Config &config() const { return cfg_; }
  bool sniffing() const { return sniff_; }

 private:
  struct Pending {
    uint8_t command = 0;
    uint32_t started_ms = 0;
    uint8_t sends = 0;
    bool to_console = false;  // started by $SEND: answer as text, not binary
  };

  uint16_t learned_mask() const;
  bool transmit(uint8_t channel, uint8_t command);
  void start(uint16_t mask, uint8_t command, uint32_t now_ms, bool to_console = false);
  void reply(uint8_t channel, uint8_t status);
  void save() { if (store_) store_->save(cfg_); }
  void printf_line(const char *fmt, ...);
  void print_channel(uint8_t n);
  void learn_from(const elero::Packet &p);

  Radio *radio_;
  Host *host_;
  Store *store_;
  Config cfg_;
  Pending pending_[stick::kMaxChannels];
  uint16_t pending_mask_ = 0;
  bool sniff_ = false;
  bool learning_ = false;
  uint32_t learn_src_ = 0;  // 0 = accept any source
};

}  // namespace emu
