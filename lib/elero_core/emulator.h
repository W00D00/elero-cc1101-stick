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

static const char kVersion[] = "0.2.0";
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
  // Transmit one FIFO buffer `repeats` times, `gap_ms` apart. Returns false
  // when nothing was sent (channel busy, chip error). Without `force` the
  // radio may refuse to send while another transmitter is on air (listen
  // before talk); with `force` it sends anyway.
  virtual bool send(const uint8_t *buf, size_t len, uint8_t repeats, uint32_t gap_ms,
                    bool force) = 0;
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
  // ---- Timing (ms) ----
  // The original W00D00/home-assistant-elero integration reads with a 2 s
  // serial timeout, so the final answer must arrive well before that.
  static const uint32_t kResendAfterMs = 500;   // no answer: send the command again
  static const uint32_t kCheckAfterMs = 1000;   // still none: ask for the status
  static const uint32_t kGiveUpAfterMs = 1500;  // answer the host with the last status
  static const uint8_t kAirRepeats = 2;         // packets per command
  static const uint32_t kAirGapMs = 50;
  // Radio busy (listen before talk): retry with 10, 20, 40 ms back-off; the
  // last retry is forced. Idea from manuschillerdev/esphome-elero.
  static const uint8_t kTxRetries = 3;
  static const uint32_t kTxBackoffMs = 10;
  static const uint32_t kTxBackoffMaxMs = 400;
  // While a blind reports "moving", ask for its status every 2 s (max 2 min)
  // so the last known status is fresh when it stops. After STOP, ignore
  // "moving" reports for 3 s (they are often late echoes).
  static const uint32_t kPollMovingMs = 2000;
  static const uint32_t kPollMaxMs = 120000;
  static const uint32_t kStopCooldownMs = 3000;
  // Pairing ("learn-in"): each step is sent as 3 packets 10 ms apart; the
  // motor's learn mode lasts a few minutes after it was powered on.
  static const uint8_t kPairPackets = 3;
  static const uint32_t kPairGapMs = 10;
  static const uint32_t kPairTimeoutMs = 300000;

  Emulator(Radio *radio, Host *host, Store *store) : radio_(radio), host_(host), store_(store) {}

  // Address used by $PAIR when no own address was set or learned yet (the
  // firmware passes the low 3 bytes of the ESP32 MAC).
  void set_default_address(uint32_t a) { default_addr_ = a & 0xFFFFFF; }

  void begin();
  void on_frame(const stick::Frame &f, uint32_t now_ms);
  void on_text(const char *line, uint32_t now_ms);
  void on_packet(const elero::Packet &p, uint32_t now_ms);
  void tick(uint32_t now_ms);

  const Config &config() const { return cfg_; }
  bool sniffing() const { return sniff_; }
  bool polling() const { return poll_; }
  bool pairing() const { return pair_.channel != 0; }

 private:
  struct Pending {          // host request waiting for the blind's answer
    uint8_t command = 0;
    uint32_t started_ms = 0;
    uint8_t sends = 0;
    bool to_console = false;  // started by $SEND: answer as text, not binary
  };
  struct Retry {            // transmission refused by the radio, to be retried
    bool waiting = false;
    uint8_t command = 0;
    uint8_t attempts = 0;
    uint32_t at_ms = 0;
  };
  struct Motion {           // background status polling while moving
    bool active = false;
    uint32_t started_ms = 0;
    uint32_t next_ms = 0;
    uint8_t last_cmd = 0xFF;
    uint32_t last_cmd_ms = 0;
  };
  enum class PairStep : uint8_t { WaitUp, WaitDown };
  struct Pair {
    uint8_t channel = 0;    // 0 = not pairing
    PairStep step = PairStep::WaitUp;
    uint32_t started_ms = 0;
    uint32_t blind = 0;     // address of a blind that answered us, 0 = none yet
  };

  uint16_t learned_mask() const;
  uint32_t own_address() const;
  bool send_packet(elero::Packet &p, uint8_t command, uint8_t packets, uint32_t gap_ms,
                   bool force);
  bool transmit(uint8_t channel, uint8_t command, uint32_t now_ms, bool force = false);
  void start(uint16_t mask, uint8_t command, uint32_t now_ms, bool to_console = false);
  void reply(uint8_t channel, uint8_t status);
  bool channel_matches(const ChannelCfg &c, const elero::Packet &p) const;
  void on_status(uint8_t ch, uint8_t status, uint32_t now_ms);
  void save() { if (store_) store_->save(cfg_); }
  void printf_line(const char *fmt, ...);
  void print_channel(uint8_t n);
  void learn_from(const elero::Packet &p);
  void pair_command(int argc, char **argv, uint32_t now_ms);
  bool pair_send(uint8_t pck_inf1, uint8_t command);
  void pair_finish();

  Radio *radio_;
  Host *host_;
  Store *store_;
  Config cfg_;
  Pending pending_[stick::kMaxChannels];
  Retry retry_[stick::kMaxChannels];
  Motion motion_[stick::kMaxChannels];
  Pair pair_;
  uint16_t pending_mask_ = 0;
  bool sniff_ = false;
  bool poll_ = true;
  bool learning_ = false;
  uint32_t learn_src_ = 0;  // 0 = accept any source
  uint32_t default_addr_ = 0;
};

}  // namespace emu
