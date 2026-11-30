# esphome-midi — agent guide

This repo holds the ESPHome external component `midi`: the base of the MIDI component suite. The workspace
guide one level up (`../AGENTS.md`) is the authority on design; this file covers what is specific to this repo.

## Purpose

- A framework-free MIDI 1.0 codec (message type, stream parser, encoder).
- `MidiPort`, the mixin every MIDI port derives from (virtual ports here, transports in sibling repos).
- The virtual port (`midi:` YAML block, `VirtualMidiPort`).
- The YAML API shared by every port: `MIDI_PORT_SCHEMA`, `register_midi_port()`, triggers, actions, condition.

Transport repos (`esphome-midi-uart`, later `-usb`, `-ble`, `-rtp`) depend on this repo and on the contract
below. Changing that contract means updating every transport.

## Layout

```
EXAMPLES.md               user-facing YAML recipe book (filtering thru, remapping, soft-thru, etc.)
components/midi/
  midi_message.h          codec: MidiType, MidiMessage, length helpers           (standard headers only)
  midi_parser.h/.cpp      codec: byte-stream parser, MidiParserStats              (standard headers only)
  midi_encoder.h/.cpp     codec: MidiEncoder (stateless), MidiStreamEncoder       (standard headers only)
  midi_port.h/.cpp        MidiPort mixin: send/receive paths, thru, counters
  midi_rx_queue.h         MidiRxQueue: other task -> main loop byte queue (ESPHome LockFreeQueue)
  automation.h            triggers (with filters), actions, IsConnectedCondition
  virtual_port.h/.cpp     VirtualMidiPort, SendTrigger
  __init__.py             schema, register_midi_port(), virtual port codegen, actions, condition
tests/
  unit/run.sh             builds and runs the host tests (codec, then glue)
  unit/test_codec.cpp     codec tests (standard headers only)
  unit/glue_check.cpp     MidiPort/trigger/action/queue tests against ESPHome core headers
  unit/glue_compile_only.cpp  compile-only check of VirtualMidiPort (needs Component, not linked)
  unit/host_stub/         stub defines.h and the two core functions the glue tests link against
  common.yaml             shared compile-test config (every trigger, action, condition, thru)
  <target>.yaml           one per platform, includes common.yaml
  esp32-idf-autoload.yaml midi only auto-loaded by a test stub transport, no midi: block
  components/midi_test_stub/  test-only transport used by the autoload test
```

## Contract transports rely on (do not break)

C++ (`esphome::midi`):
- Transport class: `class X : public Component, public midi::MidiPort` (plus e.g. `uart::UARTDevice`).
  `MidiPort` is **not** a `Component`.
- Override `void send_message_(const MidiMessage &msg)` (the message is always valid; SysEx views only live for the
  call). Report connection state transitions via `this->set_connected_(bool)` (which backs `is_connected()` and
  edge-triggers `on_connect` / `on_disconnect`).
- Call `this->setup_midi_port_()` from `setup()` (allocates the enabled RX/TX SysEx buffers) and
  `this->dump_midi_port_config_(TAG)` from `dump_config()` (logs `ID`, `Direction`, options, and counters).
- Direction flags (`rx_enabled_`, `tx_enabled_`) and `port_id_` live on `MidiPort` and are populated by
  `midi.register_midi_port()`. Transports can inspect `this->rx_enabled_` / `this->tx_enabled_` directly.
- Receive with `receive_byte_()` / `receive_bytes_()` (stream, through the parser) or
  `receive_message_(msg)` (whole messages). Main loop only. Other tasks push into a `MidiRxQueue<SLOTS, CHUNK>`
  (include `midi_rx_queue.h`) and `loop()` drains it into `receive_bytes_()`.
- Dispatch order: `on_message`/trigger callbacks, then thru targets. Thru sends only; direct self-thru is
  permitted (for serial soft-thru); indirect forwarding through a loopback port skips the origin port unless the
  target sets `allow_thru_echo`; re-entrant receive is dropped and counted.
- `MidiStreamEncoder` provides optional TX running status for stream transports.

Python (`from esphome.components import midi`):
- `midi.MidiPort` (declare transport classes with it as a parent so `cv.use_id(MidiPort)` accepts them),
  `midi.MIDI_PORT_SCHEMA` (or `midi.midi_port_schema(warn_on_self_thru=False)` for transports where self-thru is
  a normal soft-thru pattern), `midi.final_validate_midi_port` (call from the transport's `FINAL_VALIDATE_SCHEMA`
  to enforce direction rules on `thru`, triggers, and `midi.send*` actions), and
  `await midi.register_midi_port(var, config)` (needs `CONF_ID` in config).
- Transports whose direction can be auto-detected from hardware config (such as `midi_uart`) register a callback
  via `midi.register_direction_resolver(DOMAIN, resolver)` returning `(rx_enabled, tx_enabled)`.
- Transport sets `AUTO_LOAD = ["midi"]`, `MULTI_CONF = True`.
- `midi` uses `MULTI_CONF_NO_DEFAULT = True` so that auto-loading it without a `midi:` block creates no port.
- Trigger, action and option names in YAML are public API. Keep them additive (MIDI 2.0 later adds keys such as
  `value_32`, never renames).

## Tests

From the workspace root:
- Host tests: `bash esphome-midi/tests/unit/run.sh` (codec always; glue tests when `reference/esphome` or
  `$ESPHOME_SRC` has an ESPHome checkout). Uses ASan + UBSan.
- Compile tests: `esphome compile esphome-midi/tests/<target>.yaml` (`esphome config …` for validation only).
  Targets: esp32-idf, esp32-arduino, esp8266, rp2040, bk72xx, rtl87xx, ln882x, nrf52, host, esp32-idf-autoload.
- CI would need the YAMLs' `external_components` switched to git sources.

## Conventions

- Codec files include standard headers only; never `esphome/...`, never Arduino.
- No allocation in the receive or send paths after setup. The only exception is explicit user lambdas returning
  `std::vector` in byte-payload actions (`on_sysex` and `on_send` pass zero-copy `std::span<const uint8_t>` views
  in synchronous automations).
- Triggers always fire on the main loop.
- Target ESPHome 2026.11.0 (matches `reference/esphome`).
- Keep `README.md` in sync with the implemented API.
