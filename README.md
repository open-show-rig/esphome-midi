# ESPHome MIDI (`midi`)

An [ESPHome](https://esphome.io) external component for MIDI 1.0. It is the base of a suite of components:

| Component | Repository | Transport |
|---|---|---|
| `midi` | `esphome_midi` (this repo) | none — virtual ports, shared codec and YAML API |
| `midi_uart` | `esphome_midi_uart` | DIN / TRS MIDI over an ESPHome `uart` |

`midi` on its own gives you **virtual MIDI ports**: internal buses for merging several transports into one
place for automations, ad-hoc transports written in YAML (send over MQTT, ESP-NOW, Home Assistant events, …),
and testing. Every transport component builds on the same base, so every port type has the same options,
triggers and actions.

> Status: work in progress. The API below describes the intended design and may still change.

## Features

- A MIDI 1.0 parser and encoder written from the spec, with no Arduino dependency. Works with ESP-IDF.
- Running status, real-time bytes inside any message (including SysEx), SysEx of configurable length
  (truncated safely when too long), undefined and stray bytes dropped and counted.
- Triggers for every channel message type with channel / note / control filters, plus SysEx and real-time.
- Actions to send every message type, raw bytes, and to inject bytes into a port's receive path.
- MIDI thru between any ports, including between different transports, without loops.
- Builds on every platform ESPHome supports (ESP32 with ESP-IDF or Arduino, ESP8266, RP2040, LibreTiny, host).

## Installation

```yaml
external_components:
  - source: github://OWNER/esphome_midi   # placeholder until published
    components: [midi]
```

## Minimal configuration

```yaml
midi:
  - id: midi_bus
    on_note_on:
      - then:
          - logger.log:
              format: "Note on ch %u note %u vel %u"
              args: [channel, note, velocity]
```

## Configuration variables

Each entry in the `midi:` list is a virtual port. Every option except `loopback` and `on_send` is shared with
all transport components.

- **id** (*Optional*, ID): The port ID, used by actions, conditions and `thru`.
- **thru** (*Optional*, list of port IDs): Ports that every received message is forwarded to.
- **sysex_max_length** (*Optional*, int, 4–8192): Largest SysEx message kept, in bytes, including the
  `F0` and `F7`. Longer messages are cut and marked truncated. Default `128`.
- **note_on_velocity_zero_as_note_off** (*Optional*, boolean): Treat a note-on with velocity 0 as a note-off for
  the `on_note_on` / `on_note_off` triggers. Default `true`.
- **loopback** (*Optional*, boolean, virtual port only): Messages sent to this port are also received by it.
  Default `false`.

## Triggers

Channel numbers are **1–16** everywhere.

| Trigger | Lambda arguments | Filters |
|---|---|---|
| `on_message` | `const MidiMessage &msg` | — |
| `on_note_on`, `on_note_off` | `channel`, `note`, `velocity` | `channel`, `note` |
| `on_control_change` | `channel`, `control`, `value` | `channel`, `control` |
| `on_program_change` | `channel`, `program` | `channel` |
| `on_pitch_bend` | `channel`, `value` (−8192…8191) | `channel` |
| `on_channel_pressure` | `channel`, `pressure` | `channel` |
| `on_poly_pressure` | `channel`, `note`, `pressure` | `channel`, `note` |
| `on_sysex` | `const std::vector<uint8_t> &data` (includes `F0`/`F7`) | — |
| `on_realtime` | `type` | `type` |
| `on_send` (virtual port only) | `const std::vector<uint8_t> &data`, `const MidiMessage &msg` | — |

## Actions

All actions take `id` (any MIDI port) and templatable values.

`midi.send_note_on`, `midi.send_note_off`, `midi.send_control_change`, `midi.send_program_change`,
`midi.send_pitch_bend`, `midi.send_channel_pressure`, `midi.send_poly_pressure`, `midi.send_sysex`,
`midi.send_realtime`, `midi.send_raw`, `midi.inject`.

## Conditions

`midi.is_connected` (`id`).

## License

Not yet chosen.
