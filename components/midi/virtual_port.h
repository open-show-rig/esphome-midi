#pragma once

#include <cstdint>
#include <utility>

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
  void loop() override;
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

/// on_send: (data, msg). `data` is a zero-copy view of the encoded message bytes, valid only for the duration
/// of the synchronous automation.
class SendTrigger : public Trigger<ByteSpan, const MidiMessage &> {
 public:
  explicit SendTrigger(VirtualMidiPort *port) {
    port->add_on_send_callback([this](const MidiMessage &msg) {
      if (msg.is_sysex()) {
        this->trigger(ByteSpan(msg.sysex_data, msg.sysex_length), msg);
        return;
      }
      uint8_t buffer[MIDI_MAX_SHORT_MESSAGE_LENGTH];
      const size_t length = MidiEncoder::encode(msg, buffer, sizeof(buffer));
      this->trigger(ByteSpan(buffer, length), msg);
    });
  }
};

}  // namespace esphome::midi
