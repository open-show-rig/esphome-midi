#pragma once

#include <utility>
#include <vector>

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include "midi_encoder.h"
#include "midi_message.h"
#include "midi_port.h"

namespace esphome::midi {

/// A MIDI port with no hardware: the `midi:` YAML block.
///
/// Sent messages fire `on_send` (so YAML can carry them anywhere) and, with loopback on, are received by this
/// port as well. Useful as an internal bus that several transports thru into, for ad-hoc transports written in
/// YAML, and for testing.
class VirtualMidiPort : public Component, public MidiPort {
 public:
  void setup() override { this->setup_midi_port_(); }
  void dump_config() override;

  void set_loopback(bool loopback) { this->loopback_ = loopback; }
  bool get_loopback() const { return this->loopback_; }

  /// Called for every message sent out of this port, before loopback.
  template<typename F> void add_on_send_callback(F &&callback) { this->send_callback_.add(std::forward<F>(callback)); }

 protected:
  void send_message_(const MidiMessage &msg) override;

  CallbackManager<void(const MidiMessage &)> send_callback_;
  bool loopback_{false};
};

/// on_send: (data, msg). `data` is the encoded message. The vector is reused, with its capacity reserved
/// once, so sending does not allocate (except for a SysEx longer than sysex_max_length).
class SendTrigger : public Trigger<const std::vector<uint8_t> &, const MidiMessage &> {
 public:
  explicit SendTrigger(VirtualMidiPort *port) {
    const size_t reserve = port->get_sysex_max_length();
    this->data_.reserve(reserve > MIDI_MAX_SHORT_MESSAGE_LENGTH ? reserve : MIDI_MAX_SHORT_MESSAGE_LENGTH);
    port->add_on_send_callback([this](const MidiMessage &msg) {
      this->data_.resize(MidiEncoder::encoded_length(msg));
      MidiEncoder::encode(msg, this->data_.data(), this->data_.size());
      this->trigger(this->data_, msg);
    });
  }

 protected:
  std::vector<uint8_t> data_;
};

}  // namespace esphome::midi
