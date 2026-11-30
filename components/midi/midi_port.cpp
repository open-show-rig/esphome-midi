#include "midi_port.h"

#include <cinttypes>

#include "esphome/core/log.h"

namespace esphome::midi {

static const char *const TAG = "midi.port";

const MidiPort *MidiPort::active_dispatch_origin_{nullptr};

void MidiPort::setup_midi_port_() {
  const size_t len = this->sysex_max_length_;
  if (len >= 2 && this->rx_enabled_) {
    this->rx_sysex_buffer_ = std::make_unique<uint8_t[]>(len);
  } else {
    this->rx_sysex_buffer_.reset();
  }
  if (len >= 2 && this->tx_enabled_) {
    this->tx_sysex_buffer_ = std::make_unique<uint8_t[]>(len);
  } else {
    this->tx_sysex_buffer_.reset();
  }
  this->rx_parser_.set_listener(&this->rx_listener_);
  this->rx_parser_.set_sysex_buffer(this->rx_sysex_buffer_.get(), this->rx_sysex_buffer_ ? len : 0);
  this->tx_parser_.set_listener(&this->tx_listener_);
  this->tx_parser_.set_sysex_buffer(this->tx_sysex_buffer_.get(), this->tx_sysex_buffer_ ? len : 0);
}

void MidiPort::dump_midi_port_config_(const char *tag) const {
  const char *direction = this->rx_enabled_ ? (this->tx_enabled_ ? "both" : "input")
                                            : (this->tx_enabled_ ? "output" : "none");
  if (this->port_id_ != nullptr) {
    ESP_LOGCONFIG(tag, "  ID: %s", this->port_id_);
  }
  ESP_LOGCONFIG(tag,
                "  Direction: %s (RX: %s, TX: %s)\n"
                "  SysEx max length: %u\n"
                "  Note-on velocity 0 as note-off: %s\n"
                "  Allow thru echo: %s\n"
                "  Thru targets: %u",
                direction, YESNO(this->rx_enabled_), YESNO(this->tx_enabled_),
                static_cast<unsigned>(this->sysex_max_length_), YESNO(this->velocity_zero_as_note_off_),
                YESNO(this->allow_thru_echo_), static_cast<unsigned>(this->thru_targets_.size()));
  ESP_LOGCONFIG(tag,
                "  Counters: rx %" PRIu32 ", tx %" PRIu32 ", parse errors %" PRIu32 ", SysEx truncated %" PRIu32
                ", dropped loops %" PRIu32 ", tx dropped %" PRIu32,
                this->stats_.rx_messages, this->stats_.tx_messages, this->rx_parser_.stats().errors(),
                this->rx_parser_.stats().sysex_truncated, this->stats_.dropped_reentrant, this->stats_.tx_dropped);
}

void MidiPort::add_thru_target(MidiPort *target) {
  if (target == nullptr)
    return;
  this->thru_targets_.push_back(target);
}

void MidiPort::set_connected_(bool connected) {
  if (this->connected_ == connected)
    return;
  this->connected_ = connected;
  if (connected) {
    this->connect_callback_.call();
  } else {
    this->disconnect_callback_.call();
  }
}

void MidiPort::drop_out_of_range_tx(const char *action, const char *field, int32_t value) {
  ESP_LOGW(TAG, "%s: %s (%" PRId32 ") out of range; dropped", action, field, value);
  this->stats_.tx_dropped++;
}

void MidiPort::send(const MidiMessage &msg) {
  if (!this->tx_enabled_) {
    this->stats_.tx_dropped++;
    return;
  }
  if (!msg.is_valid() || (msg.is_sysex() && !MidiMessage::sysex(msg.sysex_data, msg.sysex_length).is_valid())) {
    ESP_LOGW(TAG, "Cannot send invalid MIDI message (status 0x%02X); dropped", msg.status);
    this->stats_.tx_dropped++;
    return;
  }
  this->stats_.tx_messages++;
  this->send_message_(msg);
}

void MidiPort::forward(const MidiMessage &msg, const MidiPort *origin) {
  const MidiPort *previous = this->forward_origin_;
  this->forward_origin_ = origin;
  this->send(msg);
  this->forward_origin_ = previous;
}

void MidiPort::send_bytes(const uint8_t *data, size_t length) {
  if (data == nullptr || length == 0)
    return;
  if (!this->tx_enabled_) {
    this->stats_.tx_dropped++;
    return;
  }
  if (this->in_tx_parse_) {
    // A send from inside a send (e.g. an on_send automation): the TX parser is busy.
    this->stats_.dropped_reentrant++;
    return;
  }
  this->in_tx_parse_ = true;
  this->tx_parser_.feed(data, length);
  this->in_tx_parse_ = false;
}

void MidiPort::forward_bytes(const uint8_t *data, size_t length, const MidiPort *origin) {
  const MidiPort *previous = this->forward_origin_;
  this->forward_origin_ = origin;
  this->send_bytes(data, length);
  this->forward_origin_ = previous;
}

void MidiPort::send_sysex(const uint8_t *data, size_t length) {
  if (data == nullptr)
    return;
  if (!this->tx_enabled_) {
    this->stats_.tx_dropped++;
    return;
  }
  if (length == 0) {
    static constexpr uint8_t EMPTY_SYSEX[2] = {MIDI_SYSEX_START, MIDI_SYSEX_END};
    this->send(MidiMessage::sysex(EMPTY_SYSEX, sizeof(EMPTY_SYSEX)));
    return;
  }
  const bool has_start = data[0] == MIDI_SYSEX_START;
  const bool has_end = data[length - 1] == MIDI_SYSEX_END;
  if (has_start && has_end) {
    // Already complete: send straight from the caller's buffer, whatever its length.
    this->send(MidiMessage::sysex(data, length));
    return;
  }
  if (this->in_tx_parse_) {
    this->stats_.dropped_reentrant++;
    return;
  }
  // Add the missing framing through the TX parser, which copies into its pre-allocated buffer.
  this->in_tx_parse_ = true;
  this->tx_parser_.reset();
  if (!has_start)
    this->tx_parser_.feed(MIDI_SYSEX_START);
  this->tx_parser_.feed(data, length);
  if (!has_end)
    this->tx_parser_.feed(MIDI_SYSEX_END);
  this->in_tx_parse_ = false;
}

void MidiPort::forward_sysex(const uint8_t *data, size_t length, const MidiPort *origin) {
  const MidiPort *previous = this->forward_origin_;
  this->forward_origin_ = origin;
  this->send_sysex(data, length);
  this->forward_origin_ = previous;
}

void MidiPort::TxListener::on_midi_message(const MidiMessage &msg) {
  if (msg.sysex_truncated) {
    ESP_LOGW(TAG, "SysEx to send is longer than sysex_max_length (%u); dropped",
             static_cast<unsigned>(this->port_->sysex_max_length_));
    this->port_->stats_.tx_dropped++;
    return;
  }
  this->port_->send(msg);
}

void MidiPort::receive_bytes_(const uint8_t *data, size_t length) {
  if (!this->rx_enabled_ || data == nullptr || length == 0)
    return;
  if (this->in_dispatch_) {
    // Bytes injected from inside this port's own dispatch: the parser (and its SysEx buffer) is busy.
    this->stats_.dropped_reentrant++;
    return;
  }
  this->rx_parser_.feed(data, length);
}

void MidiPort::receive_message_(const MidiMessage &msg, const MidiPort *origin) {
  if (!this->rx_enabled_ || !msg.is_valid())
    return;
  this->dispatch_(msg, origin != nullptr ? origin : this);
}

void MidiPort::dispatch_(const MidiMessage &msg, const MidiPort *origin) {
  if (this->in_dispatch_) {
    this->stats_.dropped_reentrant++;
    return;
  }
  this->in_dispatch_ = true;
  const MidiPort *previous_origin = active_dispatch_origin_;
  active_dispatch_origin_ = origin;
  this->stats_.rx_messages++;
  this->message_callback_.call(msg);
  for (MidiPort *target : this->thru_targets_) {
    if (target != this && target == origin && !target->get_allow_thru_echo())
      continue;
    target->forward(msg, origin);
  }
  active_dispatch_origin_ = previous_origin;
  this->in_dispatch_ = false;
}

}  // namespace esphome::midi
