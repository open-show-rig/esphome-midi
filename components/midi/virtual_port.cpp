#include "virtual_port.h"

#include "esphome/core/log.h"

namespace esphome::midi {

static const char *const TAG = "midi.virtual";

void VirtualMidiPort::loop() {
  // Fire on_connect once after all components have completed setup(), then leave the loop disabled.
  this->set_connected_(true);
  this->disable_loop();
}

void VirtualMidiPort::dump_config() {
  ESP_LOGCONFIG(TAG, "Virtual MIDI port:");
  this->dump_midi_port_config_(TAG);
  ESP_LOGCONFIG(TAG, "  Loopback: %s", YESNO(this->loopback_));
}

void VirtualMidiPort::send_message_(const MidiMessage &msg) {
  this->send_callback_.call(msg);
  if (this->loopback_) {
    // Keep the origin of a forwarded message, so this port does not forward it back where it came from.
    this->receive_message_(msg, this->get_forward_origin_());
  }
}

}  // namespace esphome::midi
