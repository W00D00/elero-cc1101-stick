#include "cc1101_radio.h"

namespace {

// Configuration registers
const uint8_t IOCFG2 = 0x00, IOCFG0 = 0x02, FIFOTHR = 0x03, SYNC1 = 0x04, SYNC0 = 0x05,
              PKTLEN = 0x06, PKTCTRL1 = 0x07, PKTCTRL0 = 0x08, ADDR = 0x09, CHANNR = 0x0A,
              FSCTRL1 = 0x0B, FSCTRL0 = 0x0C, FREQ2 = 0x0D, FREQ1 = 0x0E, FREQ0 = 0x0F,
              MDMCFG4 = 0x10, MDMCFG3 = 0x11, MDMCFG2 = 0x12, MDMCFG1 = 0x13, MDMCFG0 = 0x14,
              DEVIATN = 0x15, MCSM1 = 0x17, MCSM0 = 0x18, FOCCFG = 0x19, BSCFG = 0x1A,
              AGCCTRL2 = 0x1B, AGCCTRL1 = 0x1C, AGCCTRL0 = 0x1D, FREND1 = 0x21, FREND0 = 0x22,
              FSCAL3 = 0x23, FSCAL2 = 0x24, FSCAL1 = 0x25, FSCAL0 = 0x26, FSTEST = 0x29,
              TEST2 = 0x2C, TEST1 = 0x2D, TEST0 = 0x2E, PATABLE = 0x3E, FIFO = 0x3F;
// Strobes
const uint8_t SRES = 0x30, SCAL = 0x33, SRX = 0x34, STX = 0x35, SIDLE = 0x36, SFRX = 0x3A,
              SFTX = 0x3B;
// Status registers (read with burst bit)
const uint8_t PARTNUM = 0x30, VERSION = 0x31, MARCSTATE = 0x35, TXBYTES = 0x3A, RXBYTES = 0x3B;
const uint8_t READ = 0x80, BURST = 0x40;
const uint8_t MARC_IDLE = 0x01, MARC_RX = 0x0D, MARC_TX = 0x13;

const SPISettings kSpi(2000000, MSBFIRST, SPI_MODE0);

}  // namespace

volatile bool Cc1101Radio::packet_flag_ = false;

void IRAM_ATTR Cc1101Radio::on_gdo0() { packet_flag_ = true; }

void Cc1101Radio::select() {
  SPI.beginTransaction(kSpi);
  digitalWrite(csn_, LOW);
  // The chip pulls SO low when its crystal is running and it is ready.
  uint32_t t0 = micros();
  while (digitalRead(miso_) && micros() - t0 < 2000) {
  }
}

void Cc1101Radio::deselect() {
  digitalWrite(csn_, HIGH);
  SPI.endTransaction();
}

void Cc1101Radio::strobe(uint8_t cmd) {
  select();
  SPI.transfer(cmd);
  deselect();
}

void Cc1101Radio::write_reg(uint8_t addr, uint8_t value) {
  select();
  SPI.transfer(addr);
  SPI.transfer(value);
  deselect();
}

void Cc1101Radio::write_burst(uint8_t addr, const uint8_t *data, uint8_t len) {
  select();
  SPI.transfer(addr | BURST);
  for (uint8_t i = 0; i < len; i++) SPI.transfer(data[i]);
  deselect();
}

uint8_t Cc1101Radio::read_status(uint8_t addr) {
  select();
  SPI.transfer(addr | READ | BURST);
  uint8_t v = SPI.transfer(0);
  deselect();
  return v;
}

void Cc1101Radio::read_burst(uint8_t addr, uint8_t *data, uint8_t len) {
  select();
  SPI.transfer(addr | READ | BURST);
  for (uint8_t i = 0; i < len; i++) data[i] = SPI.transfer(0);
  deselect();
}

uint8_t Cc1101Radio::part_number() { return read_status(PARTNUM); }
uint8_t Cc1101Radio::version() { return read_status(VERSION); }

bool Cc1101Radio::wait_state(uint8_t state, uint32_t timeout_ms) {
  uint32_t t0 = millis();
  while ((read_status(MARCSTATE) & 0x1F) != state) {
    if (millis() - t0 > timeout_ms) return false;
    delayMicroseconds(100);
  }
  return true;
}

bool Cc1101Radio::begin() {
  pinMode(csn_, OUTPUT);
  digitalWrite(csn_, HIGH);
  pinMode(gdo0_, INPUT);
  SPI.begin(sck_, miso_, mosi_, -1);

  // Manual power-on reset sequence from the datasheet (section 19.1.2).
  digitalWrite(csn_, LOW);
  delayMicroseconds(10);
  digitalWrite(csn_, HIGH);
  delayMicroseconds(45);
  strobe(SRES);
  delay(1);

  const uint8_t ver = version();
  if (ver == 0x00 || ver == 0xFF) return false;

  configure();
  last_check_ms_ = millis();
  attachInterrupt(digitalPinToInterrupt(gdo0_), on_gdo0, FALLING);
  enter_rx();
  return true;
}

void Cc1101Radio::configure() {
  // Values match the settings proven with Elero motors by the
  // esphome-elero / eleropy projects (76.8 kBaud GFSK, 0xD391 sync).
  write_reg(IOCFG2, 0x2E);    // GDO2 tri-state (not connected)
  write_reg(IOCFG0, 0x06);    // GDO0: asserts on sync, de-asserts at end of packet
  write_reg(FIFOTHR, 0x07);
  write_reg(SYNC1, 0xD3);
  write_reg(SYNC0, 0x91);
  write_reg(PKTLEN, 0x3C);
  // PQT=4, append RSSI/LQI, CRC autoflush OFF: with autoflush the chip can
  // drop a bad packet while we are reading it and splice the next one onto
  // the length byte we already read (seen by manuschillerdev/esphome-elero).
  // Bad-CRC packets are now read and dropped in software (crc_ok flag).
  write_reg(PKTCTRL1, 0x84);
  write_reg(PKTCTRL0, 0x45);  // whitening, CRC, variable length
  write_reg(ADDR, 0x00);
  write_reg(CHANNR, 0x00);
  write_reg(FSCTRL1, 0x08);
  write_reg(FSCTRL0, 0x00);
  set_frequency(freq_);
  write_reg(MDMCFG4, 0x7B);   // RX filter 232 kHz, DRATE_E=11
  write_reg(MDMCFG3, 0x83);   // 76.8 kBaud
  write_reg(MDMCFG2, 0x13);   // GFSK, 30/32 sync bits
  write_reg(MDMCFG1, 0x52);   // 12 preamble bytes (matches the spec)
  write_reg(MDMCFG0, 0xF8);
  write_reg(DEVIATN, 0x43);   // ~35 kHz deviation
  write_reg(MCSM1, 0x3F);     // stay in RX after RX and go to RX after TX
  write_reg(MCSM0, 0x18);     // auto-calibrate IDLE -> RX/TX
  write_reg(FOCCFG, 0x1D);
  write_reg(BSCFG, 0x1F);
  write_reg(AGCCTRL2, 0xC7);
  write_reg(AGCCTRL1, 0x00);
  write_reg(AGCCTRL0, 0xB2);
  write_reg(FREND1, 0xB6);
  write_reg(FREND0, 0x10);
  write_reg(FSCAL3, 0xEA);
  write_reg(FSCAL2, 0x2A);
  write_reg(FSCAL1, 0x00);
  write_reg(FSCAL0, 0x1F);
  write_reg(FSTEST, 0x59);
  write_reg(TEST2, 0x81);
  write_reg(TEST1, 0x35);
  write_reg(TEST0, 0x09);
  const uint8_t pa[8] = {0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0};  // ~+10 dBm
  write_burst(PATABLE, pa, sizeof(pa));
}

void Cc1101Radio::set_frequency(const uint8_t freq[3]) {
  memcpy(freq_, freq, 3);
  strobe(SIDLE);
  wait_state(MARC_IDLE, 10);
  write_reg(FREQ2, freq_[0]);
  write_reg(FREQ1, freq_[1]);
  write_reg(FREQ0, freq_[2]);
  strobe(SCAL);
  delay(1);
  enter_rx();
}

void Cc1101Radio::enter_rx() {
  strobe(SIDLE);
  wait_state(MARC_IDLE, 10);
  strobe(SFRX);
  strobe(SFTX);
  strobe(SRX);
  wait_state(MARC_RX, 10);
  packet_flag_ = false;
}

bool Cc1101Radio::send(const uint8_t *buf, size_t len, uint8_t repeats, uint32_t gap_ms,
                       bool force) {
  if (len == 0 || len > 61) return false;
  bool ok = true;
  for (uint8_t r = 0; r < repeats && ok; r++) {
    if (r) delay(gap_ms);
    // Listen before talk: STX given in RX obeys MCSM1 CCA mode 3, so the chip
    // only goes to TX when the channel is clear and it is not receiving a
    // packet. If it does not start transmitting we report "busy" and the
    // caller retries later. `force` strobes STX from IDLE, which skips CCA
    // (the last retry uses it, so a noisy band can never block us).
    strobe(SIDLE);
    wait_state(MARC_IDLE, 10);
    strobe(SFTX);
    write_burst(FIFO, buf, (uint8_t)len);
    if (!force) {
      strobe(SRX);
      wait_state(MARC_RX, 5);
      delayMicroseconds(800);  // RSSI needs a few hundred us to settle for CCA
    }
    strobe(STX);
    if (!wait_state(MARC_TX, 3)) {
      busy_count_++;
      ok = false;
      break;
    }
    // ~6 ms on air at 76.8 kBaud incl. 12 byte preamble; MCSM1 returns to RX.
    uint32_t t0 = millis();
    while ((read_status(TXBYTES) & 0x7F) != 0 && millis() - t0 < 50) delayMicroseconds(200);
    ok = wait_state(MARC_RX, 50);
  }
  enter_rx();  // also clears the GDO0 flag raised by our own transmission
  return ok;
}

bool Cc1101Radio::poll_received(uint8_t *buf, size_t *len) {
  if (!packet_flag_) return false;
  packet_flag_ = false;
  const uint8_t rx = read_status(RXBYTES);
  const uint8_t n = rx & 0x7F;
  bool got = false;
  if (!(rx & 0x80) && n >= 3 && n <= 64) {
    read_burst(FIFO, buf, n);
    *len = n;
    got = buf[0] + 3u <= n;
  }
  // Anything left (overflow, partial) is discarded so the next packet starts clean.
  if ((rx & 0x80) || (read_status(RXBYTES) & 0x7F)) enter_rx();
  return got;
}

void Cc1101Radio::service(uint32_t now_ms) {
  if (now_ms - last_check_ms_ < elero::RadioWatchdog::kIntervalMs) return;
  last_check_ms_ = now_ms;
  switch (watchdog_.check(read_status(MARCSTATE))) {
    case elero::RadioWatchdog::Action::None:
      break;
    case elero::RadioWatchdog::Action::RestartRx:
    case elero::RadioWatchdog::Action::FlushRx:
      enter_rx();  // SIDLE, flush both FIFOs, SRX
      break;
    case elero::RadioWatchdog::Action::Reinit:
      strobe(SRES);
      delay(1);
      configure();
      enter_rx();
      break;
  }
}
