#pragma once

#include "esphome/components/midi/midi_port.h"
#include "esphome/core/component.h"
#include "esphome/core/log.h"

namespace esphome::midi_test_stub {

/// Test-only transport: logs each message it is asked to send.
class MidiTestStubPort : public Component, public midi::MidiPort {
 public:
  void setup() override { this->setup_midi_port_(); }
  void dump_config() override {
    ESP_LOGCONFIG("midi_test_stub", "MIDI test stub port:");
    this->dump_midi_port_config_("midi_test_stub");
  }

 protected:
  void send_message_(const midi::MidiMessage &msg) override {
    ESP_LOGD("midi_test_stub", "send status 0x%02X", msg.status);
  }
};

}  // namespace esphome::midi_test_stub
