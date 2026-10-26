// Stand-ins for the few ESPHome core functions (normally in log.cpp and helpers.cpp) that the host glue check
// links against. Logging prints to stdout.

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

namespace esphome {

// Storage growth for CallbackManager (ESPHome 2026.11-dev). Returns a buffer for `size + 1` elements holding the
// old contents and frees the old one.
void *callback_manager_grow(void *data, uint16_t size, uint16_t &capacity, size_t elem_size) {
  const uint16_t grown = static_cast<uint16_t>(size + 1);
  void *bigger = ::operator new(static_cast<size_t>(grown) * elem_size);
  if (data != nullptr) {
    std::memcpy(bigger, data, static_cast<size_t>(size) * elem_size);
    ::operator delete(data);
  }
  capacity = grown;
  return bigger;
}

void esp_log_printf_(int level, const char *tag, int line, const char *format, ...) {
  std::printf("    [log %d %s:%d] ", level, tag, line);
  va_list args;
  va_start(args, format);
  std::vprintf(format, args);
  va_end(args);
  std::printf("\n");
}

}  // namespace esphome
