# ESPHome MIDI (`midi`)

An [ESPHome](https://esphome.io) external component for MIDI 1.0. It is the base of a suite of components:

| Component | Repository | Transport |
|---|---|---|
| `midi` | `esphome-midi` (this repo) | none: virtual ports, shared codec and YAML API |
| `midi_uart` | [`esphome-midi-uart`](https://github.com/open-show-rig/esphome-midi-uart) | DIN / TRS MIDI over an ESPHome `uart` |
| `midi_usb` | [`esphome-midi-usb`](https://github.com/open-show-rig/esphome-midi-usb) | USB-MIDI 1.0 device (peripheral) over ESPHome `tinyusb` |
| `midi_ble` | [`esphome-midi-ble`](https://github.com/open-show-rig/esphome-midi-ble) | BLE-MIDI 1.0 server (peripheral) and client (central) over ESPHome's BLE stack |

`midi` on its own gives you **virtual MIDI ports**: internal buses for merging several transports into one place
for automations, ad-hoc transports written in YAML (send over MQTT, ESP-NOW, Home Assistant events, …), and
testing. Every transport component builds on the same base, so every port type has the same options, triggers and
actions.

## Features

- A MIDI 1.0 parser and encoder written from the spec, with no Arduino dependency. Works with ESP-IDF.
- Running status, real-time bytes inside any message (also inside SysEx), SysEx of configurable length (cut
  safely when too long), undefined and stray bytes dropped and counted.
- Triggers for every channel message type with channel / note / control filters, plus SysEx and real-time.
- Actions to send every message type and raw bytes, and to inject bytes into a port's receive path.
- MIDI thru between any ports, also between different transports, without loops.
- No memory allocation while receiving or sending (buffers are allocated at boot).
- Meant for every platform ESPHome supports: ESP32 (ESP-IDF or Arduino), ESP8266, RP2040, BK72xx, RTL87xx,
  LN882x, nRF52 and host.

## Requirements / Compatibility

- **ESPHome:** Developed and tested against ESPHome 2026.11.0 (and expected to work on newer releases).
  Older versions are untested, but reports of success (or failure) with them are welcome!
- **Hardware-tested:** ESP32-S3 with ESP-IDF — LilyGO T-Embed
- **Compile-tested (no hardware):** ESP32 (ESP-IDF and Arduino), ESP8266 (Arduino), RP2040 (Arduino),
  BK72xx / RTL87xx / LN882x (LibreTiny), nRF52 (Zephyr), and host.
- **Home Assistant:** Not required. Works fully standalone or alongside Home Assistant.

## Installation

```yaml
external_components:
  - source: github://open-show-rig/esphome-midi
    components: [midi]
```

## Minimal configuration

```yaml
midi:
  - id: midi_bus
    on_note_on:
      - then:
          - logger.log:
              format: "Note on: channel %u note %u velocity %u"
              args: [channel, note, velocity]
```

## Configuration variables

Each entry in the `midi:` list is a virtual port.

- **id** (*Optional*, ID): The port ID, used by actions, conditions and `thru`.
- **loopback** (*Optional*, boolean): Messages sent to this port are also received by it, so its triggers and
  thru see them. Default `false`.
- **on_send** (*Optional*, [Automation](https://esphome.io/automations/)): Runs for every message sent to this
  port. See [Triggers](#triggers).

Options shared by every MIDI port (virtual ports and all transports):

- **direction** (*Optional*, string): Override the port's direction: `input` (receive only), `output` (send only),
  or `both` (receive and send). When omitted, transports default to `both` or auto-detect from their underlying
  hardware (e.g. a UART with only `rx_pin` or only `tx_pin`). Validated at config time: `thru` sources require
  receive, `thru` targets and `midi.send*` actions require send, receive triggers (and `midi.inject`) log a
  warning when receive is disabled, virtual `loopback: true` requires `both`, and virtual `on_send` warns when
  send is disabled. Disabling a side also skips allocating its SysEx buffer.
- **thru** (*Optional*, list of port IDs): Ports that every message received on this port is sent out of. Ports of
  any type can be listed.
- **allow_thru_echo** (*Optional*, boolean): Allow messages that originated on this port to be forwarded back out
  of this port through an intermediate loopback bus, and suppress the config validation warning when this port
  lists itself in `thru`. Default `false`.
- **sysex_max_length** (*Optional*, int, 4–8192): Largest SysEx message kept, in bytes, including the `F0` and
  `F7`. Longer messages received are cut to this length (the first bytes, then `F7`). Default `128`.
- **note_on_velocity_zero_as_note_off** (*Optional*, boolean): Treat a note-on with velocity 0 as a note-off for
  `on_note_on` and `on_note_off`. `on_message` always sees the raw message. Default `true`.

### How thru works

- A forwarded message is only **sent** out of the target port. It is not received by it, so its triggers do not
  run and its own thru list is not used. Two ports that thru to each other do not loop.
- A port may list itself in `thru` (direct soft-thru), which is useful for daisy-chaining serial MIDI ports whose
  input and output connect to different devices. Transports where input and output connect to the same peer emit a
  validation warning unless `allow_thru_echo: true` is set; virtual ports with `loopback: true` reject self-thru
  as a validation error because it would cause message loops.
- When routing through an intermediate loopback virtual bus (`port -> bus -> [port, other]`), messages are not
  echoed back out of the port they originated on unless that port sets `allow_thru_echo: true`.
- To run automations once for messages from several ports, thru them all into a virtual port with
  `loopback: true` and put the automations there.

## Triggers

Channel numbers are **1–16** everywhere. Filters take one value or a list; a trigger with no filter runs for every
message of its type.

| Trigger | Lambda arguments | Filters |
|---|---|---|
| `on_connect` | — | — |
| `on_disconnect` | — | — |
| `on_message` | `const midi::MidiMessage &msg` | — |
| `on_note_on` | `uint8_t channel`, `uint8_t note`, `uint8_t velocity` | `channel`, `note` |
| `on_note_off` | `uint8_t channel`, `uint8_t note`, `uint8_t velocity` | `channel`, `note` |
| `on_control_change` | `uint8_t channel`, `uint8_t control`, `uint8_t value` | `channel`, `control` |
| `on_program_change` | `uint8_t channel`, `uint8_t program` | `channel` |
| `on_pitch_bend` | `uint8_t channel`, `int16_t value` (−8192…8191, 0 is center) | `channel` |
| `on_channel_pressure` | `uint8_t channel`, `uint8_t pressure` | `channel` |
| `on_poly_pressure` | `uint8_t channel`, `uint8_t note`, `uint8_t pressure` | `channel`, `note` |
| `on_sysex` | `std::span<const uint8_t> data` (payload without `F0`/`F7`) | — |
| `on_realtime` | `midi::MidiType type` | `type`: `clock`, `start`, `continue`, `stop`, `active_sensing`, `reset` |
| `on_send` (virtual port only) | `std::span<const uint8_t> data` (encoded wire bytes, including `F0`/`F7`), `const midi::MidiMessage &msg` | — |

`on_message`, `on_sysex`, and `on_send` pass zero-copy views (`msg.sysex_data`, `data`) that are valid only while
the trigger runs, so ESPHome rejects deferring actions (`delay:`, `wait_until:`) inside them at config validation
time. `on_connect` and `on_disconnect` allow deferring actions. Virtual ports fire `on_connect` once startup
completes and remain connected.

```yaml
midi:
  - id: midi_bus
    on_control_change:
      - channel: [1, 10]
        control: 7
        then:
          - logger.log:
              format: "Volume %u on channel %u"
              args: [value, channel]
    on_realtime:
      - type: [start, stop]
        then:
          - logger.log: "Transport changed"
```

MIDI clock arrives 24 times per quarter note (48 per second at 120 BPM). Keep `on_realtime` automations for
`clock` very light, or leave `clock` out of the `type` filter.

### `MidiMessage` in lambdas

`msg.status`, `msg.data1`, `msg.data2`, `msg.type()` (a `midi::MidiType`), `msg.channel()` (1–16, 0 for system
messages), `msg.note()`, `msg.velocity()`, `msg.control()`, `msg.value()`, `msg.program()`, `msg.pressure()`,
`msg.pitch_bend()`, `msg.song_position()`, `msg.is_channel_message()`, `msg.is_system_common()`,
`msg.is_realtime()`, `msg.is_sysex()`. For SysEx, `msg.sysex_data` / `msg.sysex_length` point at the whole message
and are only valid during the trigger; `msg.sysex_truncated` says it was cut.

## Actions

All actions take `id` (any MIDI port: virtual or transport; may be left out when there is only one port) and
templatable values.

**Trigger-context defaults:** When a `midi.send` or `midi.send_*` action runs inside a MIDI trigger
(`on_message`, `on_send`, `on_note_on`, `on_control_change`, `on_sysex`, `on_realtime`, …), any omitted message
parameter inherits from the triggering message—so you only need to specify the fields you want to override.
Outside a MIDI trigger, `channel` defaults to `1`, `send_note_on.velocity` to `127`, `send_note_off.velocity` to
`0`, `send_pitch_bend.value` to `0`, and payload fields (`note`, `control`, `value`, `program`, `pressure`,
`type`, `data`) are required.

**Origin preservation (`preserve_origin`):** Every `midi.send` and `midi.send_*` action accepts an
optional `preserve_origin` boolean. When `true`, the triggering message's origin port is carried
into the target port so that if the target is a loopback virtual bus, its `thru` list still
suppresses echoing back to the origin port (unless that origin port sets `allow_thru_echo: true`).
Origin suppression is enforced strictly on `thru`, never on direct sends. By default,
`preserve_origin` is automatically `true` when all fields are inherited unchanged from a MIDI
trigger, and `false` whenever any message field is explicitly specified or outside a MIDI trigger.

| Action | Options |
|---|---|
| `midi.send` | `type` (optional inside `on_message`/`on_send`), `channel`, `data1`, `data2`, `preserve_origin`. Inside `on_message`/`on_send`, forwards the whole `MidiMessage` (including SysEx and realtime) with optional overrides; accepts shorthand `- midi.send: port_id`. |
| `midi.send_note_on` | `channel`, `note`, `velocity` (standalone default `127`), `preserve_origin` |
| `midi.send_note_off` | `channel`, `note`, `velocity` (standalone default `0`), `preserve_origin` |
| `midi.send_control_change` | `channel`, `control`, `value`, `preserve_origin` |
| `midi.send_program_change` | `channel`, `program`, `preserve_origin` |
| `midi.send_pitch_bend` | `channel`, `value` (−8192…8191, standalone default `0`), `preserve_origin` |
| `midi.send_channel_pressure` | `channel`, `pressure`, `preserve_origin` |
| `midi.send_poly_pressure` | `channel`, `note`, `pressure`, `preserve_origin` |
| `midi.send_sysex` | `data` (byte list or lambda returning `std::vector<uint8_t>`; `F0`/`F7` added when missing; inherited inside `on_sysex`/`on_send`/`on_message`), `preserve_origin` |
| `midi.send_realtime` | `type` (`clock`, `start`, `continue`, `stop`, `active_sensing`, `reset`; inherited inside `on_realtime`/`on_send`/`on_message`), `preserve_origin` |
| `midi.send_raw` | `data` (raw MIDI bytes, list or lambda; parsed first so any port type can send them; inherited inside `on_send`), `preserve_origin` |
| `midi.inject` | `data`: raw MIDI bytes pushed into the port's **receive** path, as if they had arrived. |

`midi.send` and the typed channel-message actions accept a bare port ID (`- midi.send: midi_out`,
`- midi.send_note_off: midi_out`) when forwarding unchanged from a matching trigger. `midi.send_sysex`,
`midi.send_raw`, `midi.inject`, and `midi.send_realtime` also take their value directly when targeting a single
port:

```yaml
- midi.send_note_on:
    id: midi_bus
    channel: 10
    note: 36
    velocity: !lambda return id(level);
- midi.send_sysex:
    id: midi_bus
    data: [0x7E, 0x7F, 0x06, 0x01]   # identity request; F0/F7 added
- midi.send_raw:
    id: midi_bus
    data: [0xB0, 0x7B, 0x00]          # all notes off, channel 1
- midi.inject:
    id: midi_bus
    data: !lambda "return {0x90, 60, 100};"
```

**Range checks:** Constant YAML values are validated at config time. Dynamic lambda values that fall out of range
at runtime (for example, transposing a note above `127` or below `0`, or channel outside `1–16`) are dropped with
a warning and counted in `tx_dropped`, rather than clamped into a different note or channel.

## Conditions

- `midi.is_connected` (`id`): true when the port is connected. Virtual ports become connected once startup
  completes (and fire `on_connect`); UART ports behave the same unless `connection_timeout` is configured;
  session-based transports (USB, BLE, RTP) report their live session state.

## Examples

See [EXAMPLES.md](EXAMPLES.md) for a full collection of YAML patterns, including filtering thru, channel
remapping, octave transposition, soft-thru, and bidirectional router setups.

### Ad-hoc transport over MQTT

```yaml
midi:
  - id: mqtt_midi
    on_send:
      - mqtt.publish:
          topic: midi/out
          payload: !lambda |-
            std::string hex;
            char buf[4];
            for (uint8_t b : data) { snprintf(buf, sizeof(buf), "%02X ", b); hex += buf; }
            return hex;

mqtt:
  on_message:
    - topic: midi/in
      then:
        - midi.inject:
            id: mqtt_midi
            data: !lambda |-
              std::vector<uint8_t> out;
              for (size_t i = 0; i + 1 < x.size(); i += 3) out.push_back(strtoul(x.substr(i, 2).c_str(), nullptr, 16));
              return out;
```

### One place for automations from several transports

```yaml
midi:
  - id: midi_bus
    loopback: true
    on_note_on:
      - then:
          - light.turn_on: stage_light

midi_uart:
  - id: din_in
    uart_id: uart_midi
    thru: [midi_bus]
```

## Counters and debugging

Each port logs its YAML `ID`, effective `Direction` (RX/TX), settings, and counters in its config dump. From a
lambda: `id(port).get_stats()` (`rx_messages`, `tx_messages`, `dropped_reentrant`, `tx_dropped`) and
`id(port).get_rx_parser_stats()` (`errors()`, `stray_data_bytes`, `invalid_status_bytes`, `sysex_truncated`,
`sysex_unterminated`).

## Limitations

- MIDI 1.0 only. MIDI 2.0 / UMP is not supported yet (the API leaves room for it).
- A message received while the same port is still handling a message (for example a loopback port that sends to
  itself from its own trigger) is dropped and counted in `dropped_reentrant`, to prevent endless loops.
- `midi.send_sysex` with data that lacks `F0`/`F7` and is longer than `sysex_max_length` is dropped (a warning is
  logged). Data that already starts with `F0` and ends with `F7` is sent whatever its length.
- Each port allocates up to two `sysex_max_length` buffers at boot (one for receive and one for send, skipping
  whichever side is disabled by `direction`). `on_sysex` and `on_send` pass zero-copy `std::span` views and
  allocate no extra buffers. Keep `sysex_max_length` modest on ESP8266.

## Support

Part of [open-show-rig](https://github.com/open-show-rig). If this is useful to you, please consider
[sponsoring the maintainer](https://github.com/sponsors/bibach).

## Acknowledgments

- The [ESPHome](https://esphome.io) project and its contributors.
- The original [UART MIDI input component](https://github.com/muxa/esphome-midi) by
  [muxa](https://github.com/muxa), and the [FortySevenEffects Arduino MIDI
  Library](https://github.com/FortySevenEffects/arduino_midi_library). This work grew from this
  excellent starting point, adding features and incorporating additional transports from the
  library's collection. This component has been rebuilt from scratch for modularity and to minimize
  dependencies, particularly on the Arduino framework, for broader compatibility with modern
  ESPHome.

*open-show-rig is an independent community project and is not affiliated with or endorsed by ESPHome
or the Open Home Foundation.*

## License

This project is licensed under the same dual-license arrangement as ESPHome:

- C++ runtime code: GPL-3.0-only
- Python and other files: MIT

See [LICENSE](LICENSE) for details.
