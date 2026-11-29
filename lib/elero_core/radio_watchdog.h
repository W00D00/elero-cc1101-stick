// Health check for the CC1101 receiver.
//
// A USB stick runs for weeks without a restart. If the CC1101 ever ends up
// in IDLE, or its RX FIFO overflows, it stops hearing the blinds until it is
// put back into RX. The firmware calls RadioWatchdog::check() every
// kIntervalMs with the chip's MARCSTATE and performs the returned action.
//
// The idea (periodic MARCSTATE check, flush on overflow, re-init after
// repeated failures) follows manuschillerdev/esphome-elero (MIT). This is an
// independent implementation.
#pragma once

#include <stdint.h>

namespace elero {

class RadioWatchdog {
 public:
  static const uint32_t kIntervalMs = 5000;
  // Consecutive failed checks before the chip is reset and reconfigured.
  static const uint8_t kFailuresBeforeReset = 3;

  enum class Action : uint8_t {
    None,       // receiving (or busy with TX / calibration): leave it alone
    RestartRx,  // IDLE: strobe SRX again
    FlushRx,    // FIFO overflow / underflow: flush FIFOs, then SRX
    Reinit,     // unknown state or repeated failures: reset + reconfigure
  };

  // MARCSTATE values from the CC1101 datasheet, table 32.
  static const uint8_t kIdle = 0x01;
  static const uint8_t kRxFirst = 0x0D, kRxLast = 0x0F;      // RX, RX_END, RX_RST
  static const uint8_t kRxOverflow = 0x11;
  static const uint8_t kTxFirst = 0x12, kTxLast = 0x15;      // FSTXON .. TX_END
  static const uint8_t kTxUnderflow = 0x16;
  static const uint8_t kCalFirst = 0x03, kCalLast = 0x0C;    // VCOON .. FS_LOCK etc.

  Action check(uint8_t marcstate) {
    const uint8_t st = marcstate & 0x1F;
    Action a;
    if ((st >= kRxFirst && st <= kRxLast) || (st >= kTxFirst && st <= kTxLast) ||
        (st >= kCalFirst && st <= kCalLast) || st == 0x10 /* TXRX_SWITCH */) {
      a = Action::None;
    } else if (st == kIdle) {
      a = Action::RestartRx;
    } else if (st == kRxOverflow || st == kTxUnderflow) {
      a = Action::FlushRx;
    } else {
      a = Action::Reinit;
    }

    if (a == Action::None) {
      failures_ = 0;
      return a;
    }
    recoveries_++;
    if (a != Action::Reinit && ++failures_ >= kFailuresBeforeReset) a = Action::Reinit;
    if (a == Action::Reinit) {
      failures_ = 0;
      resets_++;
    }
    return a;
  }

  uint32_t recoveries() const { return recoveries_; }
  uint32_t resets() const { return resets_; }

 private:
  uint8_t failures_ = 0;
  uint32_t recoveries_ = 0;
  uint32_t resets_ = 0;
};

}  // namespace elero
