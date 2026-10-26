#pragma once

// MIDI 1.0 message type. Standard headers only: this file must build without ESPHome or Arduino.

#include <cstddef>
#include <cstdint>

namespace esphome::midi {

/// MIDI message types. Each value is the status byte (channel messages: with channel bits zero).
enum class MidiType : uint8_t {
  Invalid = 0x00,
  // Channel voice messages
  NoteOff = 0x80,
  NoteOn = 0x90,
  PolyPressure = 0xA0,
  ControlChange = 0xB0,
  ProgramChange = 0xC0,
  ChannelPressure = 0xD0,
  PitchBend = 0xE0,
  // System exclusive
  SystemExclusive = 0xF0,
  // System common
  TimeCodeQuarterFrame = 0xF1,
  SongPosition = 0xF2,
  SongSelect = 0xF3,
  UndefinedF4 = 0xF4,
  UndefinedF5 = 0xF5,
  TuneRequest = 0xF6,
  SystemExclusiveEnd = 0xF7,
  // System real-time
  Clock = 0xF8,
  UndefinedF9 = 0xF9,
  Start = 0xFA,
  Continue = 0xFB,
  Stop = 0xFC,
  UndefinedFD = 0xFD,
  ActiveSensing = 0xFE,
  SystemReset = 0xFF,
  // Names used by the Arduino MIDI Library
  AfterTouchPoly = PolyPressure,
  AfterTouchChannel = ChannelPressure,
};

/// True for a status byte (bit 7 set).
constexpr bool midi_is_status_byte(uint8_t b) { return (b & 0x80) != 0; }
/// True for a real-time status byte (0xF8-0xFF), including the undefined 0xF9 and 0xFD.
constexpr bool midi_is_realtime_byte(uint8_t b) { return b >= 0xF8; }
/// True for status bytes that MIDI 1.0 leaves undefined (0xF4, 0xF5, 0xF9, 0xFD).
constexpr bool midi_is_undefined_status(uint8_t b) { return b == 0xF4 || b == 0xF5 || b == 0xF9 || b == 0xFD; }

/// Total length in bytes (status included) of a message that starts with `status`.
/// Returns 0 for SysEx (variable length), for 0xF7 and undefined status bytes, and for data bytes.
constexpr size_t midi_message_length(uint8_t status) {
  if (!midi_is_status_byte(status))
    return 0;
  if (status < 0xF0) {
    const uint8_t type = status & 0xF0;
    return (type == 0xC0 || type == 0xD0) ? 2 : 3;
  }
  switch (status) {
    case 0xF1:
    case 0xF3:
      return 2;
    case 0xF2:
      return 3;
    case 0xF6:
      return 1;
    default:
      break;
  }
  if (midi_is_realtime_byte(status) && !midi_is_undefined_status(status))
    return 1;
  return 0;
}

/// Number of data bytes that follow `status` (0 for SysEx, undefined and invalid bytes).
constexpr size_t midi_data_length(uint8_t status) {
  const size_t len = midi_message_length(status);
  return len == 0 ? 0 : len - 1;
}

/// One MIDI 1.0 message.
///
/// A small value type. For SysEx, `sysex_data`/`sysex_length` point at the complete message including the
/// leading 0xF0 and trailing 0xF7. That view is only valid while the message is being dispatched; anything that
/// keeps the message must copy the bytes.
struct MidiMessage {
  uint8_t status{0};
  uint8_t data1{0};
  uint8_t data2{0};
  /// UMP group. Always 0 for MIDI 1.0; reserved for MIDI 2.0.
  uint8_t group{0};
  /// SysEx only: the parser had to cut this message because it was longer than its buffer.
  bool sysex_truncated{false};
  const uint8_t *sysex_data{nullptr};
  size_t sysex_length{0};

  // ---- Classification ----

  /// The message type. For channel messages the channel bits are removed.
  MidiType type() const {
    if (this->status >= 0x80 && this->status < 0xF0)
      return static_cast<MidiType>(this->status & 0xF0);
    return static_cast<MidiType>(this->status);
  }
  bool is_valid() const { return midi_is_status_byte(this->status) && this->status != 0xF7; }
  bool is_channel_message() const { return this->status >= 0x80 && this->status < 0xF0; }
  bool is_system_common() const { return this->status >= 0xF1 && this->status <= 0xF7; }
  bool is_realtime() const { return midi_is_realtime_byte(this->status); }
  bool is_sysex() const { return this->status == 0xF0; }
  /// Note-on with velocity above zero.
  bool is_note_on() const { return this->type() == MidiType::NoteOn && this->data2 != 0; }
  /// Note-off, or (when `velocity_zero_is_off`) a note-on with velocity zero.
  bool is_note_off(bool velocity_zero_is_off = true) const {
    return this->type() == MidiType::NoteOff ||
           (velocity_zero_is_off && this->type() == MidiType::NoteOn && this->data2 == 0);
  }

  // ---- Accessors ----

  /// Channel 1-16 for channel messages, 0 otherwise.
  uint8_t channel() const { return this->is_channel_message() ? (this->status & 0x0F) + 1 : 0; }
  uint8_t note() const { return this->data1; }
  uint8_t velocity() const { return this->data2; }
  uint8_t control() const { return this->data1; }
  uint8_t value() const { return this->data2; }
  uint8_t program() const { return this->data1; }
  /// Pressure for channel pressure (data1) and poly pressure (data2).
  uint8_t pressure() const { return this->type() == MidiType::PolyPressure ? this->data2 : this->data1; }
  /// Pitch bend as a signed value, -8192 (down) to 8191 (up), 0 is center.
  int16_t pitch_bend() const { return static_cast<int16_t>(this->raw14_() - 8192); }
  /// Song position in MIDI beats (sixteenth notes), 0-16383.
  uint16_t song_position() const { return this->raw14_(); }
  uint8_t song_number() const { return this->data1; }

  // ---- Factories (values out of range are clamped) ----

  static MidiMessage note_off(uint8_t channel, uint8_t note, uint8_t velocity = 0) {
    return channel_msg_(0x80, channel, note, velocity);
  }
  static MidiMessage note_on(uint8_t channel, uint8_t note, uint8_t velocity) {
    return channel_msg_(0x90, channel, note, velocity);
  }
  static MidiMessage poly_pressure(uint8_t channel, uint8_t note, uint8_t pressure) {
    return channel_msg_(0xA0, channel, note, pressure);
  }
  static MidiMessage control_change(uint8_t channel, uint8_t control, uint8_t value) {
    return channel_msg_(0xB0, channel, control, value);
  }
  static MidiMessage program_change(uint8_t channel, uint8_t program) {
    return channel_msg_(0xC0, channel, program, 0);
  }
  static MidiMessage channel_pressure(uint8_t channel, uint8_t pressure) {
    return channel_msg_(0xD0, channel, pressure, 0);
  }
  /// `value` is -8192..8191 (clamped).
  static MidiMessage pitch_bend(uint8_t channel, int value) {
    if (value < -8192)
      value = -8192;
    if (value > 8191)
      value = 8191;
    const unsigned raw = static_cast<unsigned>(value + 8192);
    return channel_msg_(0xE0, channel, raw & 0x7F, (raw >> 7) & 0x7F);
  }
  static MidiMessage time_code_quarter_frame(uint8_t value) { return make_(0xF1, clamp7_(value), 0); }
  /// `position` is in MIDI beats (sixteenth notes), 0-16383 (clamped).
  static MidiMessage song_position(unsigned position) {
    if (position > 16383)
      position = 16383;
    return make_(0xF2, position & 0x7F, (position >> 7) & 0x7F);
  }
  static MidiMessage song_select(uint8_t song) { return make_(0xF3, clamp7_(song), 0); }
  static MidiMessage tune_request() { return make_(0xF6, 0, 0); }
  /// A real-time message. Returns an invalid message unless `type` is a defined real-time type.
  static MidiMessage realtime(MidiType type) {
    const uint8_t s = static_cast<uint8_t>(type);
    if (!midi_is_realtime_byte(s) || midi_is_undefined_status(s))
      return MidiMessage{};
    return make_(s, 0, 0);
  }
  /// A SysEx view. `data` must be the complete message (0xF0 ... 0xF7); returns an invalid message otherwise.
  static MidiMessage sysex(const uint8_t *data, size_t length) {
    if (data == nullptr || length < 2 || data[0] != 0xF0 || data[length - 1] != 0xF7)
      return MidiMessage{};
    MidiMessage m = make_(0xF0, 0, 0);
    m.sysex_data = data;
    m.sysex_length = length;
    return m;
  }

 protected:
  uint16_t raw14_() const { return static_cast<uint16_t>((this->data1 & 0x7F) | ((this->data2 & 0x7F) << 7)); }
  static uint8_t clamp7_(unsigned v) { return v > 127 ? 127 : static_cast<uint8_t>(v); }
  static MidiMessage make_(uint8_t status, uint8_t d1, uint8_t d2) {
    MidiMessage m;
    m.status = status;
    m.data1 = d1;
    m.data2 = d2;
    return m;
  }
  static MidiMessage channel_msg_(uint8_t type, uint8_t channel, unsigned d1, unsigned d2) {
    if (channel < 1)
      channel = 1;
    if (channel > 16)
      channel = 16;
    return make_(static_cast<uint8_t>(type | (channel - 1)), clamp7_(d1), clamp7_(d2));
  }
};

}  // namespace esphome::midi
