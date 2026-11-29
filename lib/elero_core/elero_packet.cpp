#include "elero_packet.h"

#include <string.h>

#include "elero_crypto.h"

namespace elero {

namespace {

void put24(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 16);
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)v;
}

uint32_t get24(const uint8_t *p) {
  return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

}  // namespace

size_t build_command(const Packet &pkt, uint8_t command, uint8_t *out, size_t out_size) {
  if (pkt.num_dst == 0 || pkt.num_dst > kMaxDestinations) return 0;
  const bool long_addr = uses_long_address(pkt.pck_inf1);
  const size_t dst_len = long_addr ? (size_t)pkt.num_dst * 3 : pkt.num_dst;
  const size_t total = 17 + dst_len + 10;  // incl. length byte
  if (total - 1 > kMaxPacketLen || total > out_size) return 0;

  out[0] = (uint8_t)(total - 1);
  out[1] = pkt.counter;
  out[2] = pkt.pck_inf1;
  out[3] = pkt.pck_inf2;
  out[4] = pkt.hop;
  out[5] = pkt.sys_addr;
  out[6] = pkt.channel;
  put24(&out[7], pkt.src);
  put24(&out[10], pkt.bwd ? pkt.bwd : pkt.src);
  put24(&out[13], pkt.fwd ? pkt.fwd : pkt.src);
  out[16] = pkt.num_dst;
  size_t pos = 17;
  for (uint8_t i = 0; i < pkt.num_dst; i++) {
    if (long_addr) {
      put24(&out[pos], pkt.dst[i]);
      pos += 3;
    } else {
      out[pos++] = (uint8_t)pkt.dst[i];
    }
  }
  out[pos++] = pkt.payload_plain[0];
  out[pos++] = pkt.payload_plain[1];

  uint8_t enc[8] = {0};
  const uint16_t code = counter_code(pkt.counter);
  enc[0] = (uint8_t)(code >> 8);
  enc[1] = (uint8_t)code;
  enc[2] = command;
  payload_encode(enc);
  memcpy(&out[pos], enc, 8);
  pos += 8;
  return pos;
}

bool parse(const uint8_t *buf, size_t buf_len, Packet *pkt) {
  if (buf_len < 1) return false;
  const uint8_t len = buf[0];
  if (len > kMaxPacketLen || len < 17 + 10 - 1) return false;
  if ((size_t)len + 1 > buf_len) return false;

  pkt->counter = buf[1];
  pkt->pck_inf1 = buf[2];
  pkt->pck_inf2 = buf[3];
  pkt->hop = buf[4];
  pkt->sys_addr = buf[5];
  pkt->channel = buf[6];
  pkt->src = get24(&buf[7]);
  pkt->bwd = get24(&buf[10]);
  pkt->fwd = get24(&buf[13]);
  pkt->num_dst = buf[16];
  const bool long_addr = uses_long_address(pkt->pck_inf1);
  const size_t dst_len = long_addr ? (size_t)pkt->num_dst * 3 : pkt->num_dst;
  if (pkt->num_dst > kMaxDestinations) return false;
  if (17 + dst_len + 10 > (size_t)len + 1) return false;

  size_t pos = 17;
  for (uint8_t i = 0; i < pkt->num_dst; i++) {
    if (long_addr) {
      pkt->dst[i] = get24(&buf[pos]);
      pos += 3;
    } else {
      pkt->dst[i] = buf[pos++];
    }
  }
  pkt->payload_plain[0] = buf[pos++];
  pkt->payload_plain[1] = buf[pos++];
  memcpy(pkt->payload, &buf[pos], 8);
  payload_decode(pkt->payload);

  // CC1101 appends RSSI and LQI/CRC after the packet when APPEND_STATUS=1.
  if (buf_len >= (size_t)len + 3) {
    const uint8_t raw_rssi = buf[len + 1];
    const int16_t r = raw_rssi >= 128 ? (int16_t)raw_rssi - 256 : raw_rssi;
    pkt->rssi_dbm = (int16_t)(r / 2 - 74);
    pkt->lqi = buf[len + 2] & 0x7f;
    pkt->crc_ok = (buf[len + 2] & 0x80) != 0;
  } else {
    pkt->crc_ok = true;
  }
  return true;
}

}  // namespace elero
