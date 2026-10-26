# esphome_midi — agent guide

This repo holds the ESPHome external component `midi`: the base of the MIDI component suite. The workspace
guide one level up (`../CLAUDE.md`) is the authority on design; this file covers what is specific to this repo.

## Purpose

- A framework-free MIDI 1.0 codec (message type, stream parser, encoder).
- `MidiPort`, the mixin every MIDI port derives from (virtual ports here, transports in sibling repos).
- The virtual port (`midi:` YAML block, `VirtualMidiPort`).
- The YAML API shared by every port: `MIDI_PORT_SCHEMA`, `register_midi_port()`, triggers, actions, condition.

Transport repos (`esphome_midi_uart`, later `_usb`, `_ble`, `_rtp`) depend on this repo and on the contract
below. Changing that contract means updating every transport.

## Layout

```
components/midi/
  midi_message.h          codec: MidiType, MidiMessage, length helpers (std headers only)
  midi_parser.h/.cpp      codec: byte-stream parser (std headers only)
  midi_encoder.h/.cpp     codec: stateless and running-status encoders (std headers only)
  midi_port.h/.cpp        ESPHome glue: MidiPort mixin
  midi_rx_queue.h         cross-task receive queue for transports with callbacks in other tasks
  virtual_port.h/.cpp     VirtualMidiPort
  automation.h            triggers, actions, condition
  __init__.py             schema, register_midi_port(), actions, condition
tests/
  unit/                   host unit tests for the codec (run.sh)
  *.yaml                  compile tests, one per target
```

## Contract transports rely on (do not break)

C++ (`esphome::midi`):
- Transport class: `class X : public Component, public midi::MidiPort` (plus e.g. `uart::UARTDevice`).
  `MidiPort` is **not** a `Component`.
- Override `void send_message_(const MidiMessage &msg)`; optionally `bool is_connected() const`.
- Call `this->setup_midi_port_()` from `setup()` (allocates parser buffers) and
  `this->dump_midi_port_config_(TAG)` from `dump_config()`.
- Receive with `receive_byte_()` / `receive_bytes_()` (stream) or `receive_message_()` (whole messages).
  These must be called on the main loop. Other tasks push into a `MidiRxQueue` and `loop()` drains it.
- `MidiMessage` SysEx views are valid only during dispatch.

Python (`from esphome.components import midi`):
- `midi.MidiPort` (class for `cg` declarations), `midi.MIDI_PORT_SCHEMA` (extend it),
  `await midi.register_midi_port(var, config)`.
- Transport sets `AUTO_LOAD = ["midi"]`, `MULTI_CONF = True`.
- `midi` uses `MULTI_CONF_NO_DEFAULT = True` so that auto-loading it without a `midi:` block creates no port.

## Tests

From the workspace root:
- Codec unit tests: `bash esphome_midi/tests/unit/run.sh`
- Compile tests: `esphome compile esphome_midi/tests/<target>.yaml`

## Conventions

- Codec files include standard headers only; never `esphome/...`, never Arduino.
- No allocation in the receive or send paths after setup. Buffers are allocated in `setup_midi_port_()`.
- Triggers always fire on the main loop.
- Keep `README.md` in sync with the implemented API.
- No LICENSE file until Brandon picks one.
