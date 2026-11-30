#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "esphome/core/automation.h"

#include "midi_message.h"
#include "midi_port.h"

namespace esphome::midi {

// ---------------------------------------------------------------- Triggers

/// Optional channel and first-data-byte (note / control) filters shared by the channel message triggers.
/// An empty filter matches everything.
class MidiChannelFilter {
 public:
  /// Bit n set = channel n+1 accepted. 0 = all channels.
  void set_channel_mask(uint16_t mask) { this->channel_mask_ = mask; }
  /// Accept this note / control number (call once per value). No calls = all values.
  void add_data1(uint8_t value) {
    value &= MIDI_DATA_MASK;
    this->data1_mask_[value >> 5] |= 1u << (value & 31);
    this->data1_filtered_ = true;
  }

 protected:
  bool matches_(const MidiMessage &msg) const {
    if (this->channel_mask_ != 0 && (this->channel_mask_ & (1u << (msg.channel() - 1))) == 0)
      return false;
    if (this->data1_filtered_) {
      const uint8_t v = msg.data1 & MIDI_DATA_MASK;
      if ((this->data1_mask_[v >> 5] & (1u << (v & 31))) == 0)
        return false;
    }
    return true;
  }

  std::array<uint32_t, 4> data1_mask_{};
  uint16_t channel_mask_{0};
  bool data1_filtered_{false};
};

class ConnectTrigger : public Trigger<> {
 public:
  explicit ConnectTrigger(MidiPort *port) {
    port->add_on_connect_callback([this]() { this->trigger(); });
  }
};

class DisconnectTrigger : public Trigger<> {
 public:
  explicit DisconnectTrigger(MidiPort *port) {
    port->add_on_disconnect_callback([this]() { this->trigger(); });
  }
};

class MessageTrigger : public Trigger<const MidiMessage &> {
 public:
  explicit MessageTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) { this->trigger(msg); });
  }
};

/// on_note_on: (channel, note, velocity)
class NoteOnTrigger : public Trigger<uint8_t, uint8_t, uint8_t>, public MidiChannelFilter {
 public:
  explicit NoteOnTrigger(MidiPort *port) : port_(port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (msg.type() != MidiType::NoteOn)
        return;
      if (msg.velocity() == 0 && this->port_->get_note_on_velocity_zero_as_note_off())
        return;
      if (this->matches_(msg))
        this->trigger(msg.channel(), msg.note(), msg.velocity());
    });
  }

 protected:
  MidiPort *port_;
};

/// on_note_off: (channel, note, velocity)
class NoteOffTrigger : public Trigger<uint8_t, uint8_t, uint8_t>, public MidiChannelFilter {
 public:
  explicit NoteOffTrigger(MidiPort *port) : port_(port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (msg.is_note_off(this->port_->get_note_on_velocity_zero_as_note_off()) && this->matches_(msg))
        this->trigger(msg.channel(), msg.note(), msg.velocity());
    });
  }

 protected:
  MidiPort *port_;
};

/// on_control_change: (channel, control, value)
class ControlChangeTrigger : public Trigger<uint8_t, uint8_t, uint8_t>, public MidiChannelFilter {
 public:
  explicit ControlChangeTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (msg.type() == MidiType::ControlChange && this->matches_(msg))
        this->trigger(msg.channel(), msg.control(), msg.value());
    });
  }
};

/// on_program_change: (channel, program)
class ProgramChangeTrigger : public Trigger<uint8_t, uint8_t>, public MidiChannelFilter {
 public:
  explicit ProgramChangeTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (msg.type() == MidiType::ProgramChange && this->matches_(msg))
        this->trigger(msg.channel(), msg.program());
    });
  }
};

/// on_pitch_bend: (channel, value -8192..8191)
class PitchBendTrigger : public Trigger<uint8_t, int16_t>, public MidiChannelFilter {
 public:
  explicit PitchBendTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (msg.type() == MidiType::PitchBend && this->matches_(msg))
        this->trigger(msg.channel(), msg.pitch_bend());
    });
  }
};

/// on_channel_pressure: (channel, pressure)
class ChannelPressureTrigger : public Trigger<uint8_t, uint8_t>, public MidiChannelFilter {
 public:
  explicit ChannelPressureTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (msg.type() == MidiType::ChannelPressure && this->matches_(msg))
        this->trigger(msg.channel(), msg.pressure());
    });
  }
};

/// on_poly_pressure: (channel, note, pressure)
class PolyPressureTrigger : public Trigger<uint8_t, uint8_t, uint8_t>, public MidiChannelFilter {
 public:
  explicit PolyPressureTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (msg.type() == MidiType::PolyPressure && this->matches_(msg))
        this->trigger(msg.channel(), msg.note(), msg.pressure());
    });
  }
};

/// on_sysex: (data), zero-copy view of the SysEx payload without the leading 0xF0 and trailing 0xF7.
/// Valid only for the duration of the synchronous automation.
class SysexTrigger : public Trigger<ByteSpan> {
 public:
  explicit SysexTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (!msg.is_sysex() || msg.sysex_length < 2)
        return;
      this->trigger(ByteSpan(msg.sysex_data + 1, msg.sysex_length - 2));
    });
  }
};

/// on_realtime: (type). Clock arrives 24 times per quarter note: keep these automations light.
class RealtimeTrigger : public Trigger<MidiType> {
 public:
  explicit RealtimeTrigger(MidiPort *port) {
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (!msg.is_realtime())
        return;
      if (this->type_mask_ != 0 &&
          (this->type_mask_ & (1u << (msg.status - midi_status_byte(MidiType::Clock)))) == 0)
        return;
      this->trigger(msg.type());
    });
  }
  /// Bit n set = real-time status 0xF8+n accepted. 0 = all.
  void set_type_mask(uint8_t mask) { this->type_mask_ = mask; }

 protected:
  uint8_t type_mask_{0};
};

// ---------------------------------------------------------------- Actions

template<typename... Ts> class MidiPortAction : public Action<Ts...> {
 public:
  explicit MidiPortAction(MidiPort *port) : port_(port) {}
  void set_preserve_origin(bool preserve) { this->preserve_origin_ = preserve; }

 protected:
  void send_(const MidiMessage &msg) {
    if (this->preserve_origin_) {
      this->port_->forward(msg, MidiPort::current_dispatch_origin());
    } else {
      this->port_->send(msg);
    }
  }
  bool check_channel_(const char *action, int32_t ch) {
    if (ch < 1 || ch > 16) {
      this->port_->drop_out_of_range_tx(action, "channel", ch);
      return false;
    }
    return true;
  }
  bool check_data_(const char *action, const char *field, int32_t v) {
    if (v < 0 || v > MIDI_DATA_MASK) {
      this->port_->drop_out_of_range_tx(action, field, v);
      return false;
    }
    return true;
  }
  bool check_pitch_bend_(const char *action, int32_t v) {
    if (v < -8192 || v > 8191) {
      this->port_->drop_out_of_range_tx(action, "value", v);
      return false;
    }
    return true;
  }

  MidiPort *port_;
  bool preserve_origin_{false};
};

/// Generic send action: forwards a trigger's MidiMessage (or builds one from `type`) with optional field overrides.
template<typename... Ts> class SendMessageAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(MidiMessage, base_message)
  TEMPLATABLE_VALUE(MidiType, type)
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, data1)
  TEMPLATABLE_VALUE(int32_t, data2)

  void play(const Ts &...x) override {
    MidiMessage msg = this->base_message_.has_value() ? this->base_message_.value(x...) : MidiMessage{};
    if (this->type_.has_value()) {
      const uint8_t type_byte = midi_status_byte(this->type_.value(x...));
      if (type_byte >= MIDI_STATUS_BIT && type_byte < MIDI_SYSEX_START) {
        const int32_t ch =
            this->channel_.has_value() ? this->channel_.value(x...) : (msg.channel() != 0 ? msg.channel() : 1);
        if (!this->check_channel_("midi.send", ch))
          return;
        msg.status = static_cast<uint8_t>(type_byte | (ch - 1));
      } else {
        msg.status = type_byte;
      }
      if (!msg.is_sysex()) {
        msg.sysex_data = nullptr;
        msg.sysex_length = 0;
        msg.sysex_truncated = false;
      }
    } else if (this->channel_.has_value() && msg.is_channel_message()) {
      const int32_t ch = this->channel_.value(x...);
      if (!this->check_channel_("midi.send", ch))
        return;
      msg.status = static_cast<uint8_t>((msg.status & MIDI_CHANNEL_TYPE_MASK) | (ch - 1));
    }
    if (this->data1_.has_value()) {
      const int32_t d1 = this->data1_.value(x...);
      if (!this->check_data_("midi.send", "data1", d1))
        return;
      msg.data1 = static_cast<uint8_t>(d1);
    }
    if (this->data2_.has_value()) {
      const int32_t d2 = this->data2_.value(x...);
      if (!this->check_data_("midi.send", "data2", d2))
        return;
      msg.data2 = static_cast<uint8_t>(d2);
    }
    this->send_(msg);
  }
};

template<typename... Ts> class SendNoteOnAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, note)
  TEMPLATABLE_VALUE(int32_t, velocity)
  void play(const Ts &...x) override {
    const int32_t ch = this->channel_.value(x...);
    const int32_t n = this->note_.value(x...);
    const int32_t vel = this->velocity_.value(x...);
    if (!this->check_channel_("midi.send_note_on", ch) || !this->check_data_("midi.send_note_on", "note", n) ||
        !this->check_data_("midi.send_note_on", "velocity", vel))
      return;
    this->send_(MidiMessage::note_on(ch, n, vel));
  }
};

template<typename... Ts> class SendNoteOffAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, note)
  TEMPLATABLE_VALUE(int32_t, velocity)
  void play(const Ts &...x) override {
    const int32_t ch = this->channel_.value(x...);
    const int32_t n = this->note_.value(x...);
    const int32_t vel = this->velocity_.value(x...);
    if (!this->check_channel_("midi.send_note_off", ch) || !this->check_data_("midi.send_note_off", "note", n) ||
        !this->check_data_("midi.send_note_off", "velocity", vel))
      return;
    this->send_(MidiMessage::note_off(ch, n, vel));
  }
};

template<typename... Ts> class SendControlChangeAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, control)
  TEMPLATABLE_VALUE(int32_t, value)
  void play(const Ts &...x) override {
    const int32_t ch = this->channel_.value(x...);
    const int32_t ctrl = this->control_.value(x...);
    const int32_t val = this->value_.value(x...);
    if (!this->check_channel_("midi.send_control_change", ch) ||
        !this->check_data_("midi.send_control_change", "control", ctrl) ||
        !this->check_data_("midi.send_control_change", "value", val))
      return;
    this->send_(MidiMessage::control_change(ch, ctrl, val));
  }
};

template<typename... Ts> class SendProgramChangeAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, program)
  void play(const Ts &...x) override {
    const int32_t ch = this->channel_.value(x...);
    const int32_t prog = this->program_.value(x...);
    if (!this->check_channel_("midi.send_program_change", ch) ||
        !this->check_data_("midi.send_program_change", "program", prog))
      return;
    this->send_(MidiMessage::program_change(ch, prog));
  }
};

template<typename... Ts> class SendPitchBendAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, value)
  void play(const Ts &...x) override {
    const int32_t ch = this->channel_.value(x...);
    const int32_t val = this->value_.value(x...);
    if (!this->check_channel_("midi.send_pitch_bend", ch) || !this->check_pitch_bend_("midi.send_pitch_bend", val))
      return;
    this->send_(MidiMessage::pitch_bend(ch, val));
  }
};

template<typename... Ts> class SendChannelPressureAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, pressure)
  void play(const Ts &...x) override {
    const int32_t ch = this->channel_.value(x...);
    const int32_t press = this->pressure_.value(x...);
    if (!this->check_channel_("midi.send_channel_pressure", ch) ||
        !this->check_data_("midi.send_channel_pressure", "pressure", press))
      return;
    this->send_(MidiMessage::channel_pressure(ch, press));
  }
};

template<typename... Ts> class SendPolyPressureAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(int32_t, channel)
  TEMPLATABLE_VALUE(int32_t, note)
  TEMPLATABLE_VALUE(int32_t, pressure)
  void play(const Ts &...x) override {
    const int32_t ch = this->channel_.value(x...);
    const int32_t n = this->note_.value(x...);
    const int32_t press = this->pressure_.value(x...);
    if (!this->check_channel_("midi.send_poly_pressure", ch) ||
        !this->check_data_("midi.send_poly_pressure", "note", n) ||
        !this->check_data_("midi.send_poly_pressure", "pressure", press))
      return;
    this->send_(MidiMessage::poly_pressure(ch, n, press));
  }
};

template<typename... Ts> class SendRealtimeAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(MidiType, type)
  void play(const Ts &...x) override { this->send_(MidiMessage::realtime(this->type_.value(x...))); }
};

/// Base for actions that take a byte payload: constant bytes (set once at setup), a zero-copy span lambda,
/// or a user lambda returning std::vector<uint8_t>.
template<typename... Ts> class MidiBytesAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  void set_data_static(const std::vector<uint8_t> &data) { this->data_static_ = data; }
  template<typename V> void set_data_template(V value) { this->data_template_ = value; }
  template<typename V> void set_data_span_template(V value) { this->data_span_template_ = value; }

  void play(const Ts &...x) override {
    if (this->data_span_template_.has_value()) {
      const ByteSpan data = this->data_span_template_.value(x...);
      this->apply_(data.data(), data.size());
    } else if (this->data_template_.has_value()) {
      const std::vector<uint8_t> data = this->data_template_.value(x...);
      this->apply_(data.data(), data.size());
    } else {
      this->apply_(this->data_static_.data(), this->data_static_.size());
    }
  }

 protected:
  virtual void apply_(const uint8_t *data, size_t length) = 0;

  std::vector<uint8_t> data_static_;
  TemplatableValue<std::vector<uint8_t>, Ts...> data_template_{};
  TemplatableValue<ByteSpan, Ts...> data_span_template_{};
};

/// Adds F0/F7 when missing.
template<typename... Ts> class SendSysexAction : public MidiBytesAction<Ts...> {
 public:
  using MidiBytesAction<Ts...>::MidiBytesAction;

 protected:
  void apply_(const uint8_t *data, size_t length) override {
    if (this->preserve_origin_) {
      this->port_->forward_sysex(data, length, MidiPort::current_dispatch_origin());
    } else {
      this->port_->send_sysex(data, length);
    }
  }
};

template<typename... Ts> class SendRawAction : public MidiBytesAction<Ts...> {
 public:
  using MidiBytesAction<Ts...>::MidiBytesAction;

 protected:
  void apply_(const uint8_t *data, size_t length) override {
    if (this->preserve_origin_) {
      this->port_->forward_bytes(data, length, MidiPort::current_dispatch_origin());
    } else {
      this->port_->send_bytes(data, length);
    }
  }
};

template<typename... Ts> class InjectAction : public MidiBytesAction<Ts...> {
 public:
  using MidiBytesAction<Ts...>::MidiBytesAction;

 protected:
  void apply_(const uint8_t *data, size_t length) override { this->port_->inject(data, length); }
};

// ---------------------------------------------------------------- Conditions

template<typename... Ts> class IsConnectedCondition : public Condition<Ts...> {
 public:
  explicit IsConnectedCondition(MidiPort *port) : port_(port) {}
  bool check(const Ts &...) override { return this->port_->is_connected(); }

 protected:
  MidiPort *port_;
};

}  // namespace esphome::midi
