#pragma once

// MIDI 1.0 byte-stream parser. Standard headers only.

#include <cstddef>
#include <cstdint>

#include "midi_message.h"

namespace esphome::midi {

/// Receives complete messages from a MidiParser.
class MidiParserListener {
 public:
  virtual void on_midi_message(const MidiMessage &msg) = 0;

 protected:
  ~MidiParserListener() = default;
};

/// Counters kept by a MidiParser. They wrap around at 2^32.
struct MidiParserStats {
  uint32_t messages{0};
  /// Data bytes with no status to belong to (no running status), dropped.
  uint32_t stray_data_bytes{0};
  /// Undefined status bytes (0xF4, 0xF5, 0xF9, 0xFD) and 0xF7 outside SysEx, dropped.
  uint32_t invalid_status_bytes{0};
  /// SysEx messages cut because they were longer than the buffer.
  uint32_t sysex_truncated{0};
  /// SysEx messages ended by a status byte other than 0xF7 (still delivered, with 0xF7 added).
  uint32_t sysex_unterminated{0};

  uint32_t errors() const { return this->stray_data_bytes + this->invalid_status_bytes; }
};

/// Byte-stream state machine that turns MIDI 1.0 bytes into MidiMessages.
///
/// - Running status is supported for channel messages.
/// - Real-time bytes (0xF8-0xFF) can appear anywhere, also inside other messages and SysEx. They are delivered at
///   once and do not change the parser state.
/// - SysEx ends with 0xF7 or with any other non-real-time status byte. In the second case the message is still
///   delivered (with 0xF7 added) and then the new status byte is processed.
/// - SysEx longer than the buffer is cut: the first `capacity - 1` bytes plus 0xF7 are delivered, with
///   `sysex_truncated` set. The buffer is never overrun.
/// - With no SysEx buffer (or a buffer under 2 bytes) SysEx messages are counted as truncated and dropped.
///
/// The SysEx buffer is owned by the caller and must outlive the parser. Delivered SysEx views point into it and are
/// only valid until the next call to feed().
class MidiParser {
 public:
  MidiParser() = default;
  explicit MidiParser(MidiParserListener *listener) : listener_(listener) {}

  void set_listener(MidiParserListener *listener) { this->listener_ = listener; }
  void set_sysex_buffer(uint8_t *buffer, size_t capacity) {
    this->sysex_buffer_ = buffer;
    this->sysex_capacity_ = capacity;
    this->reset();
  }
  size_t get_sysex_capacity() const { return this->sysex_capacity_; }

  void feed(uint8_t byte);
  void feed(const uint8_t *data, size_t length) {
    for (size_t i = 0; i < length; i++)
      this->feed(data[i]);
  }
  /// Forget any partial message and the running status. Counters are kept.
  void reset();

  /// True while a SysEx message has started and not yet ended.
  bool in_sysex() const { return this->in_sysex_; }

  const MidiParserStats &stats() const { return this->stats_; }
  void reset_stats() { this->stats_ = MidiParserStats{}; }

 protected:
  void emit_(const MidiMessage &msg);
  void start_sysex_();
  void end_sysex_(bool terminated);
  void handle_status_(uint8_t byte);
  void handle_data_(uint8_t byte);

  MidiParserListener *listener_{nullptr};
  uint8_t *sysex_buffer_{nullptr};
  size_t sysex_capacity_{0};
  size_t sysex_length_{0};
  MidiParserStats stats_{};
  /// Status of the message being collected. For channel messages it stays set after the message completes
  /// (running status); for system common messages it is cleared.
  uint8_t pending_status_{0};
  uint8_t data_needed_{0};
  uint8_t data_count_{0};
  uint8_t data1_{0};
  bool in_sysex_{false};
  bool sysex_truncated_{false};
};

}  // namespace esphome::midi
