// Compile-only host check (never linked): code that needs esphome::Component, whose implementation pulls in
// the whole Application.

#include "automation.h"
#include "virtual_port.h"

namespace esphome::midi {

void glue_compile_only_check() {
  static VirtualMidiPort port;
  port.set_loopback(true);
  static ConnectTrigger on_conn(&port);
  static DisconnectTrigger on_disc(&port);
  static SendTrigger trigger(&port);
  static SendSysexAction<ByteSpan, const MidiMessage &> action(&port);
  action.set_data_span_template([](ByteSpan data, const MidiMessage &) -> ByteSpan { return data; });
  port.send(MidiMessage::note_on(1, 60, 100));
}

}  // namespace esphome::midi
