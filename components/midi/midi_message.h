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

/// Convert a MidiType enumerator to its wire status byte.
constexpr uint8_t midi_status_byte(MidiType type) { return static_cast<uint8_t>(type); }

static constexpr uint8_t MIDI_STATUS_BIT = 0x80;
static constexpr uint8_t MIDI_DATA_MASK = 0x7F;
static constexpr uint8_t MIDI_CHANNEL_TYPE_MASK = 0xF0;
static constexpr uint8_t MIDI_CHANNEL_MASK = 0x0F;
static constexpr uint8_t MIDI_SYSEX_START = midi_status_byte(MidiType::SystemExclusive);
static constexpr uint8_t MIDI_SYSEX_END = midi_status_byte(MidiType::SystemExclusiveEnd);

/// True for a status byte (bit 7 set).
constexpr bool midi_is_status_byte(uint8_t b) { return (b & MIDI_STATUS_BIT) != 0; }
/// True for a real-time status byte (0xF8-0xFF), including the undefined 0xF9 and 0xFD.
constexpr bool midi_is_realtime_byte(uint8_t b) { return b >= midi_status_byte(MidiType::Clock); }
/// True for status bytes that MIDI 1.0 leaves undefined (0xF4, 0xF5, 0xF9, 0xFD).
constexpr bool midi_is_undefined_status(uint8_t b) {
  switch (static_cast<MidiType>(b)) {
    case MidiType::UndefinedF4:
    case MidiType::UndefinedF5:
    case MidiType::UndefinedF9:
    case MidiType::UndefinedFD:
      return true;
    default:
      return false;
  }
}

/// Total length in bytes (status included) of a message that starts with `status`.
/// Returns 0 for SysEx (variable length), for 0xF7 and undefined status bytes, and for data bytes.
constexpr size_t midi_message_length(uint8_t status) {
  if (!midi_is_status_byte(status))
    return 0;
  if (status < MIDI_SYSEX_START) {
    const auto type = static_cast<MidiType>(status & MIDI_CHANNEL_TYPE_MASK);
    return (type == MidiType::ProgramChange || type == MidiType::ChannelPressure) ? 2 : 3;
  }
  switch (static_cast<MidiType>(status)) {
    case MidiType::TimeCodeQuarterFrame:
    case MidiType::SongSelect:
      return 2;
    case MidiType::SongPosition:
      return 3;
    case MidiType::TuneRequest:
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
    if (this->is_channel_message())
      return static_cast<MidiType>(this->status & MIDI_CHANNEL_TYPE_MASK);
    return static_cast<MidiType>(this->status);
  }
  bool is_valid() const { return midi_is_status_byte(this->status) && this->status != MIDI_SYSEX_END; }
  bool is_channel_message() const { return this->status >= MIDI_STATUS_BIT && this->status < MIDI_SYSEX_START; }
  bool is_system_common() const {
    return this->status >= midi_status_byte(MidiType::TimeCodeQuarterFrame) && this->status <= MIDI_SYSEX_END;
  }
  bool is_realtime() const { return midi_is_realtime_byte(this->status); }
  bool is_sysex() const { return this->status == MIDI_SYSEX_START; }
  /// Note-on with velocity above zero.
  bool is_note_on() const { return this->type() == MidiType::NoteOn && this->data2 != 0; }
  /// Note-off, or (when `velocity_zero_is_off`) a note-on with velocity zero.
  bool is_note_off(bool velocity_zero_is_off = true) const {
    return this->type() == MidiType::NoteOff ||
           (velocity_zero_is_off && this->type() == MidiType::NoteOn && this->data2 == 0);
  }

  // ---- Accessors ----

  /// Channel 1-16 for channel messages, 0 otherwise.
  uint8_t channel() const { return this->is_channel_message() ? (this->status & MIDI_CHANNEL_MASK) + 1 : 0; }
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

  // ---- Factories (values out of range return an invalid message) ----

  static MidiMessage note_off(int channel, int note, int velocity = 0) {
    return channel_msg_(MidiType::NoteOff, channel, note, velocity);
  }
  static MidiMessage note_on(int channel, int note, int velocity) {
    return channel_msg_(MidiType::NoteOn, channel, note, velocity);
  }
  static MidiMessage poly_pressure(int channel, int note, int pressure) {
    return channel_msg_(MidiType::PolyPressure, channel, note, pressure);
  }
  static MidiMessage control_change(int channel, int control, int value) {
    return channel_msg_(MidiType::ControlChange, channel, control, value);
  }
  static MidiMessage program_change(int channel, int program) {
    return channel_msg_(MidiType::ProgramChange, channel, program, 0);
  }
  static MidiMessage channel_pressure(int channel, int pressure) {
    return channel_msg_(MidiType::ChannelPressure, channel, pressure, 0);
  }
  /// `value` is -8192..8191; out-of-range channel or value returns an invalid message.
  static MidiMessage pitch_bend(int channel, int value) {
    if (value < -8192 || value > 8191)
      return MidiMessage{};
    const int raw = value + 8192;
    return channel_msg_(MidiType::PitchBend, channel, raw & MIDI_DATA_MASK, (raw >> 7) & MIDI_DATA_MASK);
  }
  static MidiMessage time_code_quarter_frame(int value) {
    if (value < 0 || value > MIDI_DATA_MASK)
      return MidiMessage{};
    return make_(MidiType::TimeCodeQuarterFrame, static_cast<uint8_t>(value), 0);
  }
  /// `position` is in MIDI beats (sixteenth notes), 0-16383; out-of-range returns an invalid message.
  static MidiMessage song_position(int position) {
    if (position < 0 || position > 16383)
      return MidiMessage{};
    return make_(MidiType::SongPosition, static_cast<uint8_t>(position & MIDI_DATA_MASK),
                 static_cast<uint8_t>((position >> 7) & MIDI_DATA_MASK));
  }
  static MidiMessage song_select(int song) {
    if (song < 0 || song > MIDI_DATA_MASK)
      return MidiMessage{};
    return make_(MidiType::SongSelect, static_cast<uint8_t>(song), 0);
  }
  static MidiMessage tune_request() { return make_(MidiType::TuneRequest, 0, 0); }
  /// A real-time message. Returns an invalid message unless `type` is a defined real-time type.
  static MidiMessage realtime(MidiType type) {
    const uint8_t s = midi_status_byte(type);
    if (!midi_is_realtime_byte(s) || midi_is_undefined_status(s))
      return MidiMessage{};
    return make_(s, 0, 0);
  }
  /// A SysEx view. `data` must be the complete message (0xF0 ... 0xF7); returns an invalid message otherwise.
  static MidiMessage sysex(const uint8_t *data, size_t length) {
    if (data == nullptr || length < 2 || data[0] != MIDI_SYSEX_START || data[length - 1] != MIDI_SYSEX_END)
      return MidiMessage{};
    MidiMessage m = make_(MidiType::SystemExclusive, 0, 0);
    m.sysex_data = data;
    m.sysex_length = length;
    return m;
  }

 protected:
  uint16_t raw14_() const {
    return static_cast<uint16_t>((this->data1 & MIDI_DATA_MASK) | ((this->data2 & MIDI_DATA_MASK) << 7));
  }
  static MidiMessage make_(uint8_t status, uint8_t d1, uint8_t d2) {
    MidiMessage m;
    m.status = status;
    m.data1 = d1;
    m.data2 = d2;
    return m;
  }
  static MidiMessage make_(MidiType type, uint8_t d1, uint8_t d2) { return make_(midi_status_byte(type), d1, d2); }
  static MidiMessage channel_msg_(MidiType type, int channel, int d1, int d2) {
    if (channel < 1 || channel > 16 || d1 < 0 || d1 > MIDI_DATA_MASK || d2 < 0 || d2 > MIDI_DATA_MASK)
      return MidiMessage{};
    return make_(static_cast<uint8_t>(midi_status_byte(type) | (channel - 1)), static_cast<uint8_t>(d1),
                 static_cast<uint8_t>(d2));
  }
};

}  // namespace esphome::midi
