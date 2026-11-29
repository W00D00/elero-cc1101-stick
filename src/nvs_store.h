#pragma once

#include <Preferences.h>

#include "emulator.h"

// Keeps the emulator configuration in the ESP32 NVS flash partition.
class NvsStore : public emu::Store {
 public:
  bool load(emu::Config *cfg) override {
    Preferences p;
    if (!p.begin("elero", true)) return false;
    size_t n = p.getBytesLength("cfg");
    bool ok = n == sizeof(emu::Config) && p.getBytes("cfg", cfg, sizeof(emu::Config)) == n;
    p.end();
    return ok;
  }
  void save(const emu::Config &cfg) override {
    Preferences p;
    if (!p.begin("elero", false)) return;
    p.putBytes("cfg", &cfg, sizeof(cfg));
    p.end();
  }
};
