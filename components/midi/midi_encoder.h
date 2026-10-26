#pragma once

// MIDI 1.0 message to bytes. Standard headers only.

#include <cstddef>
#include <cstdint>

#include "midi_message.h"

namespace esphome::midi {

/// Largest encoded size of any message except SysEx.
static constexpr size_t MIDI_MAX_SHORT_MESSAGE_LENGTH = 3;

/// Stateless encoder.
class MidiEncoder {
 public:
  /// Number of bytes `msg` needs when encoded in full (0 for an invalid message).
  static size_t encoded_length(const MidiMessage &msg);
  /// Write `msg` to `out`. Returns the number of bytes written, or 0 if the message is invalid or does not fit
  /// in `capacity` (nothing useful is written then).
  static size_t encode(const MidiMessage &msg, uint8_t *out, size_t capacity);
};

/// Encoder for a byte stream, with optional running status (off by default).
///
/// With running status on, the status byte of a channel message is left out when it matches the previous
/// channel message. System common messages and SysEx clear the running status; real-time messages do not
/// touch it.
class MidiStreamEncoder {
 public:
  void set_running_status(bool enabled) {
    this->running_status_enabled_ = enabled;
    this->running_status_ = 0;
  }
  bool get_running_status() const { return this->running_status_enabled_; }

  /// Like MidiEncoder::encode(), but may omit the status byte. Updates the running status only when the
  /// message was written.
  size_t encode(const MidiMessage &msg, uint8_t *out, size_t capacity);

  /// Update the running status for a message the caller writes itself (e.g. a SysEx written straight from
  /// its view).
  void note_sent(const MidiMessage &msg);

  /// Forget the running status, so the next channel message is sent with its status byte. Call this after
  /// anything else is written to the stream, or periodically for receivers that may have missed a status.
  void reset() { this->running_status_ = 0; }

 protected:
  bool running_status_enabled_{false};
  uint8_t running_status_{0};
};

}  // namespace esphome::midi
