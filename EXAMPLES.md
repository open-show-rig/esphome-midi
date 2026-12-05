# ESPHome MIDI — YAML Examples

A collection of configuration patterns for the [`midi`](README.md) base component and transports such as
[`midi_uart`](https://github.com/open-show-rig/esphome-midi-uart/blob/main/README.md),
[`midi_usb`](https://github.com/open-show-rig/esphome-midi-usb/blob/main/README.md), and
[`midi_ble`](https://github.com/open-show-rig/esphome-midi-ble/blob/main/README.md).

All examples assume you have listed the required `external_components` sources in your config.

---

## 1. Serial DIN soft-thru (daisy-chaining)

When a UART port's MIDI IN and MIDI OUT cables connect to **different** devices (e.g., controller → ESP32 →
synth), list the port's own ID in `thru` to pass incoming messages straight out. `midi_uart` suppresses the
self-thru warning automatically.

```yaml
uart:
  - id: uart_midi
    rx_pin: GPIO16
    tx_pin: GPIO17
    baud_rate: 31250
    rx_buffer_size: 512

midi_uart:
  - id: din
    uart_id: uart_midi
    thru: [din]
    on_program_change:
      - channel: 1
        then:
          - logger.log:
              format: "Observed program %u on ch 1"
              args: [program]
```

---

## 2. Filtering thru — Approach A: Single bus with conditional `midi.send`

`thru` itself is unconditional, so to filter messages before forwarding them back out a DIN port (for example,
consuming channel 16 locally for stage lighting so a downstream synth never sees it), route incoming messages into
a loopback virtual bus and conditionally forward with `midi.send`:

```yaml
uart:
  - id: uart_midi
    rx_pin: GPIO16
    tx_pin: GPIO17
    baud_rate: 31250
    rx_buffer_size: 512

midi:
  - id: midi_bus
    loopback: true
    # Channel 16 controls local lighting and is not forwarded to DIN OUT
    on_note_on:
      - channel: 16
        then:
          - logger.log:
              format: "Local lighting cue: note %u vel %u"
              args: [note, velocity]
    # Forward everything except channel 16 (channel 1-15, SysEx, realtime, etc.)
    on_message:
      - if:
          condition:
            lambda: return msg.channel() != 16;
          then:
            - midi.send: din

midi_uart:
  - id: din
    uart_id: uart_midi
    thru: [midi_bus]
```

Because `midi.send: din` sends directly to the non-loopback `din` port (origin suppression is only enforced on
`thru`), `allow_thru_echo` is not needed here.

---

## 3. Filtering thru — Approach B: Input bus + filtered fan-out bus

When you have multiple outputs (e.g., `din_1`, `din_2`, or USB/BLE ports) and want a single outbound
fan-out bus, split local processing (`midi_in_bus`) from outbound fan-out (`midi_out_bus`):

```yaml
midi:
  # All incoming traffic lands here first
  - id: midi_in_bus
    loopback: true
    on_note_on:
      - channel: 16
        then:
          - logger.log: "Local ch 16 cue"
    # Pass everything except channel 16 to the fan-out bus.
    # Because no fields are overridden, `midi.send` automatically sets
    # `preserve_origin: true`, keeping the original source port's identity.
    on_message:
      - if:
          condition:
            lambda: return msg.channel() != 16;
          then:
            - midi.send: midi_out_bus

  # Distributes filtered messages to all output ports
  - id: midi_out_bus
    loopback: true
    thru: [din_1, din_2]

midi_uart:
  - id: din_1
    uart_id: uart_1
    thru: [midi_in_bus]
    # Opt din_1 into receiving its own messages back through midi_out_bus
    # (for daisy-chained IN/OUT), while din_2 remains protected from echo.
    allow_thru_echo: true
  - id: din_2
    uart_id: uart_2
    thru: [midi_in_bus]
```

Key behaviors here:
- A message arriving on `din_1` (channel ≠ 16) flows `din_1` → `midi_in_bus` → `midi_out_bus` → **`din_1` and
  `din_2`** (because `din_1` sets `allow_thru_echo: true`).
- A message arriving on `din_2` (channel ≠ 16) flows `din_2` → `midi_in_bus` → `midi_out_bus` → **`din_1` only**
  (because `preserve_origin: true` preserved `din_2` as the origin, and `din_2` leaves `allow_thru_echo: false`).
- To ignore origin on a single send action without enabling `allow_thru_echo` on the port, pass
  `preserve_origin: false`:
  ```yaml
  - midi.send:
      id: midi_out_bus
      preserve_origin: false
  ```

---

## 4. Filtering & transforming with typed triggers (context-defaulting sends)

Inside a MIDI trigger (`on_note_on`, `on_control_change`, `on_message`, etc.), any omitted parameter on
`midi.send_*` or `midi.send` inherits automatically from the trigger's message—so you only write the fields you
want to change.

```yaml
midi_uart:
  - id: din_in
    uart_id: uart_1
    # Transpose channel 1 notes up one octave (channel and velocity are inherited)
    on_note_on:
      - channel: 1
        then:
          - midi.send_note_on:
              id: din_out
              note: !lambda return note + 12;
    on_note_off:
      - channel: 1
        then:
          - midi.send_note_off:
              id: din_out
              note: !lambda return note + 12;
    # Remap CC 7 (volume) from channel 1 to channel 2 (control and value are inherited)
    on_control_change:
      - channel: 1
        control: 7
        then:
          - midi.send_control_change:
              id: din_out
              channel: 2
    # Pass program changes unchanged using the shorthand port ID form
    on_program_change:
      - channel: [1, 2]
        then:
          - midi.send_program_change: din_out
    # Forward SysEx and transport realtime messages unchanged
    on_sysex:
      - then:
          - midi.send_sysex:
              id: din_out
    on_realtime:
      - type: [start, stop, continue]
        then:
          - midi.send_realtime:
              id: din_out

  - id: din_out
    uart_id: uart_2
```

When a send action overrides a field (such as `note` or `channel` above), `preserve_origin` defaults to `false`
since it is sending a modified message. Add `preserve_origin: true` if you are sending into a loopback bus and
still want origin-echo suppression on that transformed message.

---

## 5. Remapping channel across all message types with `midi.send`

`midi.send` inside `on_message` forwards any message type (channel voice, system common, real-time, and SysEx)
while letting you selectively override `type`, `channel`, `data1`, or `data2`. Non-channel messages (like SysEx or
clock) ignore a `channel` override and pass through intact:

```yaml
midi_uart:
  - id: din_in
    uart_id: uart_1
    on_message:
      - then:
          - midi.send:
              id: din_out
              channel: 3
  - id: din_out
    uart_id: uart_2
```

---

## 6. Bidirectional router / MidiFire / WIDI Core echo

On transports where RX and TX share a single peer (such as BLE-MIDI or USB-MIDI), listing a port in its own
`thru` emits a config validation warning. If the remote side is a MIDI router (e.g., MidiFire on an iPad or a
WIDI Core hub) where echoing back to the same transport is intentional, set `allow_thru_echo: true` to silence
the warning and also permit indirect echo through a loopback bus:

```yaml
midi:
  - id: bus
    loopback: true
    thru: [din_1, ble]

midi_ble:
  - id: ble
    type: server
    thru: [ble]                # or thru: [bus]
    allow_thru_echo: true      # suppresses self-thru warning & enables hub echo
```

---

## 7. Ad-hoc transport over MQTT (virtual port `on_send` + `midi.inject`)

A virtual port with `loopback: false` (the default) can bridge MIDI to any other ESPHome component:

```yaml
midi:
  - id: mqtt_midi
    on_send:
      - mqtt.publish:
          topic: midi/out
          payload: !lambda |-
            std::string hex;
            char buf[4];
            for (uint8_t b : data) {
              snprintf(buf, sizeof(buf), "%02X ", b);
              hex += buf;
            }
            return hex;

mqtt:
  on_message:
    - topic: midi/in
      then:
        - midi.inject:
            id: mqtt_midi
            data: !lambda |-
              std::vector<uint8_t> out;
              for (size_t i = 0; i + 1 < x.size(); i += 3) {
                out.push_back(strtoul(x.substr(i, 2).c_str(), nullptr, 16));
              }
              return out;
```

---

## 8. Standalone sends from buttons with `midi.is_connected`

Outside a MIDI trigger, `channel` defaults to `1`, `send_note_on.velocity` defaults to `127`,
`send_note_off.velocity` defaults to `0`, and `send_pitch_bend.value` defaults to `0`. `midi.send` can also be
used standalone by specifying `type`:

```yaml
button:
  - platform: template
    name: "MIDI Panic (All Notes Off)"
    on_press:
      - if:
          condition:
            midi.is_connected: din_out
          then:
            - midi.send_control_change:
                id: din_out
                channel: 1
                control: 123
                value: 0
            - midi.send:
                id: din_out
                type: tune_request
            - midi.send_sysex:
                id: din_out
                data: [0x7E, 0x7F, 0x06, 0x01]   # identity request; F0/F7 added
```
