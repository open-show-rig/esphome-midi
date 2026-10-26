// Compile-only host check (never linked): code that needs esphome::Component, whose implementation pulls in
// the whole Application.

#include "automation.h"
#include "virtual_port.h"

namespace esphome::midi {

void glue_compile_only_check() {
  static VirtualMidiPort port;
  port.set_loopback(true);
  static SendTrigger trigger(&port);
  static SendSysexAction<const std::vector<uint8_t> &, const MidiMessage &> action(&port);
  action.set_data_template([](const std::vector<uint8_t> &data, const MidiMessage &) -> std::vector<uint8_t> {
    return data;
  });
  port.send(MidiMessage::note_on(1, 60, 100));
}

}  // namespace esphome::midi
