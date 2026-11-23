#include "RcCaps.h"

#include <stdio.h>

#include "port/nvs_util.h"

namespace rc_caps {

namespace {

const char *kNs = "rc_caps";
const char *kKey = "caps";
constexpr uint8_t kVer = 1;

struct Blob {
  uint8_t ver;
  uint8_t bypass;
  uint8_t clean;
};

bool s_bypass = true;
bool s_clean = true;

}  // namespace

void load() {
  Blob b;
  if (nvs_util::loadBlob(kNs, kKey, &b, sizeof(b)) && b.ver == kVer) {
    s_bypass = b.bypass != 0;
    s_clean = b.clean != 0;
  }
  printf("[CAPS] bypass %s, clean %s\n", s_bypass ? "yes" : "no", s_clean ? "yes" : "no");
}

bool bypass() { return s_bypass; }
bool clean() { return s_clean; }

void set(bool bypass, bool clean) {
  if (bypass == s_bypass && clean == s_clean) return;
  s_bypass = bypass;
  s_clean = clean;
  const Blob b = {kVer, (uint8_t)bypass, (uint8_t)clean};
  nvs_util::saveBlob(kNs, kKey, &b, sizeof(b));
  printf("[CAPS] -> bypass %s, clean %s\n", bypass ? "yes" : "no", clean ? "yes" : "no");
}

bool modeAllowed(RC::UiMode m) {
  switch (m) {
    case RC::UI_BYPASS:
    case RC::UI_BP_POSITIVE:
    case RC::UI_BP_NEGATIVE: return s_bypass;
    case RC::UI_CLEAN: return s_clean;
    default: return true;
  }
}

}  // namespace rc_caps
