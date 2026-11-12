#include "nvs_util.h"

#include "nvs.h"

namespace nvs_util {

namespace {

// Opens ns, runs fn(handle), commits when writing, closes.
template <typename F>
bool with(const char *ns, nvs_open_mode_t mode, F fn) {
  nvs_handle_t h;
  if (nvs_open(ns, mode, &h) != ESP_OK) return false;
  bool ok = fn(h);
  if (ok && mode == NVS_READWRITE) ok = nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

}  // namespace

bool loadBlob(const char *ns, const char *key, void *out, size_t size) {
  return with(ns, NVS_READONLY, [&](nvs_handle_t h) {
    size_t len = size;
    return nvs_get_blob(h, key, out, &len) == ESP_OK && len == size;
  });
}

bool saveBlob(const char *ns, const char *key, const void *data, size_t size) {
  return with(ns, NVS_READWRITE, [&](nvs_handle_t h) { return nvs_set_blob(h, key, data, size) == ESP_OK; });
}

bool loadU16(const char *ns, const char *key, uint16_t *out) {
  return with(ns, NVS_READONLY, [&](nvs_handle_t h) { return nvs_get_u16(h, key, out) == ESP_OK; });
}

bool saveU16(const char *ns, const char *key, uint16_t v) {
  return with(ns, NVS_READWRITE, [&](nvs_handle_t h) { return nvs_set_u16(h, key, v) == ESP_OK; });
}

bool loadU32(const char *ns, const char *key, uint32_t *out) {
  return with(ns, NVS_READONLY, [&](nvs_handle_t h) { return nvs_get_u32(h, key, out) == ESP_OK; });
}

bool saveU32(const char *ns, const char *key, uint32_t v) {
  return with(ns, NVS_READWRITE, [&](nvs_handle_t h) { return nvs_set_u32(h, key, v) == ESP_OK; });
}

}  // namespace nvs_util
