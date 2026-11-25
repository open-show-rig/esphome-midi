#include "midi_encoder.h"

#include <cstring>

namespace esphome::midi {

size_t MidiEncoder::encoded_length(const MidiMessage &msg) {
  if (!msg.is_valid())
    return 0;
  if (msg.is_sysex())
    return MidiMessage::sysex(msg.sysex_data, msg.sysex_length).is_valid() ? msg.sysex_length : 0;
  return midi_message_length(msg.status);
}

size_t MidiEncoder::encode(const MidiMessage &msg, uint8_t *out, size_t capacity) {
  const size_t len = encoded_length(msg);
  if (len == 0 || out == nullptr || len > capacity)
    return 0;
  if (msg.is_sysex()) {
    std::memcpy(out, msg.sysex_data, len);
    return len;
  }
  out[0] = msg.status;
  if (len > 1)
    out[1] = msg.data1 & MIDI_DATA_MASK;
  if (len > 2)
    out[2] = msg.data2 & MIDI_DATA_MASK;
  return len;
}

size_t MidiStreamEncoder::encode(const MidiMessage &msg, uint8_t *out, size_t capacity) {
  if (this->running_status_enabled_ && msg.is_channel_message() && msg.status == this->running_status_) {
    const size_t len = midi_data_length(msg.status);
    if (out == nullptr || len > capacity)
      return 0;
    out[0] = msg.data1 & MIDI_DATA_MASK;
    if (len > 1)
      out[1] = msg.data2 & MIDI_DATA_MASK;
    return len;
  }
  const size_t len = MidiEncoder::encode(msg, out, capacity);
  if (len != 0)
    this->note_sent(msg);
  return len;
}

void MidiStreamEncoder::note_sent(const MidiMessage &msg) {
  if (msg.is_realtime())
    return;
  if (msg.is_channel_message() && this->running_status_enabled_) {
    this->running_status_ = msg.status;
  } else {
    this->running_status_ = 0;
  }
}

}  // namespace esphome::midi
