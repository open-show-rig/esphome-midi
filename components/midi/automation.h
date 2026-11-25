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

/// on_sysex: (data), the complete message including F0 and F7.
/// The vector is reused: its capacity is reserved once, so receiving does not allocate.
class SysexTrigger : public Trigger<const std::vector<uint8_t> &> {
 public:
  explicit SysexTrigger(MidiPort *port) {
    this->data_.reserve(port->get_sysex_max_length());
    port->add_on_message_callback([this](const MidiMessage &msg) {
      if (!msg.is_sysex())
        return;
      this->data_.assign(msg.sysex_data, msg.sysex_data + msg.sysex_length);
      this->trigger(this->data_);
    });
  }

 protected:
  std::vector<uint8_t> data_;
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

  MidiPort *port_;
  bool preserve_origin_{false};
};

/// Generic send action: forwards a trigger's MidiMessage (or builds one from `type`) with optional field overrides.
template<typename... Ts> class SendMessageAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(MidiMessage, base_message)
  TEMPLATABLE_VALUE(MidiType, type)
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(uint8_t, data1)
  TEMPLATABLE_VALUE(uint8_t, data2)

  void play(const Ts &...x) override {
    MidiMessage msg = this->base_message_.has_value() ? this->base_message_.value(x...) : MidiMessage{};
    if (this->type_.has_value()) {
      const uint8_t type_byte = midi_status_byte(this->type_.value(x...));
      if (type_byte >= MIDI_STATUS_BIT && type_byte < MIDI_SYSEX_START) {
        const uint8_t ch = clamp_channel_(
            this->channel_.has_value() ? this->channel_.value(x...) : (msg.channel() != 0 ? msg.channel() : 1));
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
      const uint8_t ch = clamp_channel_(this->channel_.value(x...));
      msg.status = static_cast<uint8_t>((msg.status & MIDI_CHANNEL_TYPE_MASK) | (ch - 1));
    }
    if (this->data1_.has_value())
      msg.data1 = clamp_data_(this->data1_.value(x...));
    if (this->data2_.has_value())
      msg.data2 = clamp_data_(this->data2_.value(x...));
    this->send_(msg);
  }

 protected:
  static uint8_t clamp_channel_(uint8_t ch) { return ch < 1 ? 1 : (ch > 16 ? 16 : ch); }
  static uint8_t clamp_data_(uint8_t v) { return v > MIDI_DATA_MASK ? MIDI_DATA_MASK : v; }
};

template<typename... Ts> class SendNoteOnAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(uint8_t, note)
  TEMPLATABLE_VALUE(uint8_t, velocity)
  void play(const Ts &...x) override {
    this->send_(MidiMessage::note_on(this->channel_.value(x...), this->note_.value(x...), this->velocity_.value(x...)));
  }
};

template<typename... Ts> class SendNoteOffAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(uint8_t, note)
  TEMPLATABLE_VALUE(uint8_t, velocity)
  void play(const Ts &...x) override {
    this->send_(
        MidiMessage::note_off(this->channel_.value(x...), this->note_.value(x...), this->velocity_.value(x...)));
  }
};

template<typename... Ts> class SendControlChangeAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(uint8_t, control)
  TEMPLATABLE_VALUE(uint8_t, value)
  void play(const Ts &...x) override {
    this->send_(MidiMessage::control_change(this->channel_.value(x...), this->control_.value(x...),
                                            this->value_.value(x...)));
  }
};

template<typename... Ts> class SendProgramChangeAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(uint8_t, program)
  void play(const Ts &...x) override {
    this->send_(MidiMessage::program_change(this->channel_.value(x...), this->program_.value(x...)));
  }
};

template<typename... Ts> class SendPitchBendAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(int16_t, value)
  void play(const Ts &...x) override {
    this->send_(MidiMessage::pitch_bend(this->channel_.value(x...), this->value_.value(x...)));
  }
};

template<typename... Ts> class SendChannelPressureAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(uint8_t, pressure)
  void play(const Ts &...x) override {
    this->send_(MidiMessage::channel_pressure(this->channel_.value(x...), this->pressure_.value(x...)));
  }
};

template<typename... Ts> class SendPolyPressureAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(uint8_t, channel)
  TEMPLATABLE_VALUE(uint8_t, note)
  TEMPLATABLE_VALUE(uint8_t, pressure)
  void play(const Ts &...x) override {
    this->send_(
        MidiMessage::poly_pressure(this->channel_.value(x...), this->note_.value(x...), this->pressure_.value(x...)));
  }
};

template<typename... Ts> class SendRealtimeAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  TEMPLATABLE_VALUE(MidiType, type)
  void play(const Ts &...x) override { this->send_(MidiMessage::realtime(this->type_.value(x...))); }
};

/// Base for actions that take a byte payload: constant bytes (set once at setup) or a lambda.
template<typename... Ts> class MidiBytesAction : public MidiPortAction<Ts...> {
 public:
  using MidiPortAction<Ts...>::MidiPortAction;
  void set_data_static(const std::vector<uint8_t> &data) { this->data_static_ = data; }
  template<typename V> void set_data_template(V value) { this->data_template_ = value; }

  void play(const Ts &...x) override {
    if (this->data_template_.has_value()) {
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
