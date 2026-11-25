#include "midi_parser.h"

namespace esphome::midi {

void MidiParser::reset() {
  this->pending_status_ = 0;
  this->data_needed_ = 0;
  this->data_count_ = 0;
  this->data1_ = 0;
  this->in_sysex_ = false;
  this->sysex_truncated_ = false;
  this->sysex_length_ = 0;
}

void MidiParser::emit_(const MidiMessage &msg) {
  this->stats_.messages++;
  if (this->listener_ != nullptr)
    this->listener_->on_midi_message(msg);
}

void MidiParser::feed(uint8_t byte) {
  if (midi_is_realtime_byte(byte)) {
    // Real-time bytes never change the parser state.
    if (midi_is_undefined_status(byte)) {
      this->stats_.invalid_status_bytes++;
      return;
    }
    MidiMessage msg;
    msg.status = byte;
    this->emit_(msg);
    return;
  }
  if (midi_is_status_byte(byte)) {
    this->handle_status_(byte);
  } else {
    this->handle_data_(byte);
  }
}

void MidiParser::handle_status_(uint8_t byte) {
  if (this->in_sysex_) {
    if (byte == MIDI_SYSEX_END) {
      this->end_sysex_(true);
      return;
    }
    // Any other status byte ends the SysEx; then handle the new status normally.
    this->end_sysex_(false);
  }

  // Every non-real-time status byte drops a partial message.
  this->data_count_ = 0;

  if (byte == MIDI_SYSEX_END || midi_is_undefined_status(byte)) {
    // Stray end-of-exclusive or undefined system common: drop. Both count as system common, which
    // cancels running status.
    this->stats_.invalid_status_bytes++;
    this->pending_status_ = 0;
    return;
  }
  if (byte == MIDI_SYSEX_START) {
    this->pending_status_ = 0;
    this->start_sysex_();
    return;
  }

  const uint8_t needed = static_cast<uint8_t>(midi_data_length(byte));
  if (needed == 0) {
    // Tune request: complete on its own, and it cancels running status.
    this->pending_status_ = 0;
    MidiMessage msg;
    msg.status = byte;
    this->emit_(msg);
    return;
  }
  this->pending_status_ = byte;
  this->data_needed_ = needed;
}

void MidiParser::handle_data_(uint8_t byte) {
  if (this->in_sysex_) {
    if (this->sysex_capacity_ >= 2 && this->sysex_length_ < this->sysex_capacity_ - 1) {
      this->sysex_buffer_[this->sysex_length_++] = byte;
    } else {
      this->sysex_truncated_ = true;
    }
    return;
  }
  if (this->pending_status_ == 0) {
    this->stats_.stray_data_bytes++;
    return;
  }
  if (this->data_count_ == 0) {
    this->data1_ = byte;
  }
  this->data_count_++;
  if (this->data_count_ < this->data_needed_)
    return;

  MidiMessage msg;
  msg.status = this->pending_status_;
  msg.data1 = this->data1_;
  msg.data2 = this->data_needed_ == 2 ? byte : 0;
  this->data_count_ = 0;
  if (this->pending_status_ >= MIDI_SYSEX_START) {
    // System common messages do not set running status.
    this->pending_status_ = 0;
  }
  this->emit_(msg);
}

void MidiParser::start_sysex_() {
  this->in_sysex_ = true;
  this->sysex_truncated_ = false;
  this->sysex_length_ = 0;
  if (this->sysex_capacity_ >= 2) {
    this->sysex_buffer_[this->sysex_length_++] = MIDI_SYSEX_START;
  } else {
    this->sysex_truncated_ = true;
  }
}

void MidiParser::end_sysex_(bool terminated) {
  this->in_sysex_ = false;
  if (!terminated)
    this->stats_.sysex_unterminated++;
  if (this->sysex_truncated_)
    this->stats_.sysex_truncated++;
  if (this->sysex_capacity_ < 2) {
    // Nowhere to keep the message; it was counted as truncated above.
    return;
  }
  // start_sysex_() and handle_data_() always leave room for this byte.
  this->sysex_buffer_[this->sysex_length_++] = MIDI_SYSEX_END;
  MidiMessage msg;
  msg.status = MIDI_SYSEX_START;
  msg.sysex_data = this->sysex_buffer_;
  msg.sysex_length = this->sysex_length_;
  msg.sysex_truncated = this->sysex_truncated_;
  this->sysex_length_ = 0;
  this->sysex_truncated_ = false;
  this->emit_(msg);
}

}  // namespace esphome::midi
