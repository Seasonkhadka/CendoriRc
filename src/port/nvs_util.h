/*
 * One-call NVS reads / writes (open, get / set, commit, close) for settings
 * stored as a single key. The namespaces, keys and value formats are the
 * callers' own - this only removes the repeated open/close code.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace nvs_util {

// True only if the key exists and holds exactly `size` bytes.
bool loadBlob(const char *ns, const char *key, void *out, size_t size);
bool saveBlob(const char *ns, const char *key, const void *data, size_t size);

bool loadU16(const char *ns, const char *key, uint16_t *out);
bool saveU16(const char *ns, const char *key, uint16_t v);

bool loadU32(const char *ns, const char *key, uint32_t *out);
bool saveU32(const char *ns, const char *key, uint32_t v);

}  // namespace nvs_util
