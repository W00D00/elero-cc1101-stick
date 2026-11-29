// Elero "Proline2" bidirectional RF payload obfuscation.
//
// The 8 encrypted payload bytes of an Elero RF packet are scrambled with a
// nibble substitution table, a running nibble addition and an XOR with a
// 16-bit code derived from the packet counter.
//
// Algorithm reverse engineered by QuadCorei8085:
//   https://github.com/QuadCorei8085/elero_protocol  (MIT License)
// This file is an independent re-implementation of that algorithm.
#pragma once

#include <stdint.h>

namespace elero {

// The 16-bit code that goes into the first two (encrypted) payload bytes.
uint16_t counter_code(uint8_t counter);

// In-place encode of 8 bytes: msg[0..1] = counter code, msg[2..6] = data,
// msg[7] is overwritten with the parity byte.
void payload_encode(uint8_t msg[8]);

// In-place decode of 8 bytes received over the air.
void payload_decode(uint8_t msg[8]);

}  // namespace elero
