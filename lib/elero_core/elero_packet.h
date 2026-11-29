// Elero Proline2 bidirectional RF packet (the CC1101 FIFO content).
//
// Layout (see the Elero "Proline2" specification, section 1.1):
//   [0]      length (bytes after this one, excluding RSSI/LQI)
//   [1]      packet counter
//   [2]      packet info 1   (0x6a = command to a blind, 0xca/0xc9 = blind status)
//   [3]      packet info 2
//   [4]      hop info
//   [5]      system address (always 0x01)
//   [6]      source group / channel
//   [7..9]   source address
//   [10..12] backward address
//   [13..15] forward address
//   [16]     destination count
//   [17..]   destinations: 3-byte blind addresses for targeted packets
//            (0x69/0x6a commands, 0xc9/0xca status), 1-byte channel
//            selectors for remote button / pairing packets (0x44/0x45/0x70)
//   then     payload: 2 plain bytes + 8 encrypted bytes
//   (RX only) RSSI, LQI|CRC_OK appended by the CC1101
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace elero {

static const uint8_t kMaxDestinations = 10;
static const uint8_t kMaxPacketLen = 57;   // FIFO payload limit from the spec
static const uint8_t kFifoSize = 64;

// RF commands (payload byte 4 after decryption)
static const uint8_t kCmdCheck = 0x00;
static const uint8_t kCmdStop = 0x10;
static const uint8_t kCmdUp = 0x20;
static const uint8_t kCmdTilt = 0x24;         // "ventilation" position
static const uint8_t kCmdDown = 0x40;
static const uint8_t kCmdIntermediate = 0x44;
static const uint8_t kCmdProgram = 0x80;      // "P" button (pairing), in 0x70 packets

static const uint8_t kPckInfCommand = 0x6a;     // targeted command (what the stick sends)
static const uint8_t kPckInfCommandAlt = 0x69;
static const uint8_t kPckInfStatusA = 0xca;     // blind status reply
static const uint8_t kPckInfStatusB = 0xc9;
static const uint8_t kPckInfButton = 0x44;      // hand remote button, 1-byte channel selector
static const uint8_t kPckInfButtonGroup = 0x45;
static const uint8_t kPckInfProgram = 0x70;     // pairing ("P") packet, 1-byte selector

// Packet types with 3-byte destination addresses. The 1-byte selector types
// are listed explicitly; unknown types fall back to the old "> 0x60" rule.
inline bool uses_long_address(uint8_t pck_inf1) {
  switch (pck_inf1) {
    case kPckInfCommand:
    case kPckInfCommandAlt:
    case kPckInfStatusA:
    case kPckInfStatusB:
      return true;
    case kPckInfButton:
    case kPckInfButtonGroup:
    case kPckInfProgram:
      return false;
    default:
      return pck_inf1 > 0x60;
  }
}

// Packets a remote or stick sends to blinds (as opposed to status replies).
inline bool is_command_type(uint8_t pck_inf1) {
  return pck_inf1 == kPckInfCommand || pck_inf1 == kPckInfCommandAlt ||
         pck_inf1 == kPckInfButton || pck_inf1 == kPckInfButtonGroup ||
         pck_inf1 == kPckInfProgram;
}

struct Packet {
  uint8_t counter = 0;
  uint8_t pck_inf1 = kPckInfCommand;
  uint8_t pck_inf2 = 0x00;
  uint8_t hop = 0x0a;
  uint8_t sys_addr = 0x01;
  uint8_t channel = 0;
  uint32_t src = 0;
  uint32_t bwd = 0;
  uint32_t fwd = 0;
  uint8_t num_dst = 0;
  uint32_t dst[kMaxDestinations] = {0};
  uint8_t payload_plain[2] = {0x00, 0x04};
  // Decrypted payload: [0..1] counter code, [2..6] data, [7] parity.
  // For a command packet the command byte is payload[2].
  // For a blind status packet the state is payload[6].
  uint8_t payload[8] = {0};

  // Receive-only metadata
  int16_t rssi_dbm = 0;
  uint8_t lqi = 0;
  bool crc_ok = false;
};

// Build the over-the-air FIFO bytes for a command packet. Fills
// payload[0..1] with the counter code and encrypts. Returns number of bytes
// written to out (including the leading length byte), 0 on error.
size_t build_command(const Packet &pkt, uint8_t command, uint8_t *out, size_t out_size);

// Parse a received FIFO buffer (length byte first, RSSI/LQI appended).
// Decrypts the payload. Returns false if the buffer is malformed.
bool parse(const uint8_t *buf, size_t buf_len, Packet *pkt);

// Helper for status packets.
inline bool is_status(const Packet &p) {
  return p.pck_inf1 == kPckInfStatusA || p.pck_inf1 == kPckInfStatusB;
}
inline uint8_t status_of(const Packet &p) { return p.payload[6]; }
inline uint8_t command_of(const Packet &p) { return p.payload[2]; }

// Blind states that mean "still moving" (the blind will report again).
inline bool is_moving_state(uint8_t st) {
  return st == 0x08 || st == 0x09 || st == 0x0a || st == 0x0b;
}

}  // namespace elero
