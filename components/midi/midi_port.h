#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "esphome/core/helpers.h"

#include "midi_encoder.h"
#include "midi_message.h"
#include "midi_parser.h"

namespace esphome::midi {

/// Non-owning view of MIDI bytes, valid only for the duration of a synchronous trigger callback.
using ByteSpan = std::span<const uint8_t>;

static constexpr uint16_t DEFAULT_SYSEX_MAX_LENGTH = 128;

/// Counters kept by every port. They wrap around at 2^32.
struct MidiPortStats {
  /// Messages dispatched to triggers (received, injected, or looped back).
  uint32_t rx_messages{0};
  /// Messages handed to the transport (sent by actions, send_bytes() and thru).
  uint32_t tx_messages{0};
  /// Messages and bytes dropped because they arrived while this port was already dispatching (loops).
  uint32_t dropped_reentrant{0};
  /// Messages that could not be sent: invalid, or SysEx that did not fit the TX buffer.
  uint32_t tx_dropped{0};
};

/// Base of every MIDI port: virtual ports and transports.
///
/// A mixin, not a Component: transports derive from Component (and often another ESPHome base) and from MidiPort.
/// All public methods and the receive_*() helpers must be called on the main loop.
///
/// Receive path: transport -> receive_*() -> (parser) -> callbacks/triggers -> thru targets.
/// Send path: send() -> send_message_() (implemented by the transport).
class MidiPort {
 public:
  MidiPort() : rx_listener_(this), tx_listener_(this) {}
  virtual ~MidiPort() = default;
  MidiPort(const MidiPort &) = delete;
  MidiPort &operator=(const MidiPort &) = delete;

  // ---- Sending ----

  /// Send one message out of this port.
  void send(const MidiMessage &msg);
  /// Send one message out of this port while carrying `origin` (for loopback thru origin suppression).
  void forward(const MidiMessage &msg, const MidiPort *origin);
  /// Send raw MIDI bytes. The bytes are parsed into messages first, so this works the same for every transport.
  /// A message may span several calls (e.g. a long SysEx).
  void send_bytes(const uint8_t *data, size_t length);
  /// Like send_bytes(), carrying `origin` into each resulting message sent.
  void forward_bytes(const uint8_t *data, size_t length, const MidiPort *origin);
  /// Send a SysEx message. Adds the leading 0xF0 and the trailing 0xF7 if they are missing.
  void send_sysex(const uint8_t *data, size_t length);
  /// Like send_sysex(), carrying `origin` into the resulting SysEx message sent.
  void forward_sysex(const uint8_t *data, size_t length, const MidiPort *origin);

  /// Origin port of the message currently being dispatched on the main loop, or nullptr if none.
  static const MidiPort *current_dispatch_origin() { return active_dispatch_origin_; }

  // ---- Receive path ----

  /// Push raw MIDI bytes into this port's receive path, as if the transport had received them.
  void inject(const uint8_t *data, size_t length) { this->receive_bytes_(data, length); }
  /// Push one message into this port's receive path, as if the transport had received it.
  void inject(const MidiMessage &msg) { this->receive_message_(msg); }

  /// Register a callback for every received message. The message (and any SysEx view) is only valid during the
  /// call.
  template<typename F> void add_on_message_callback(F &&callback) {
    this->message_callback_.add(std::forward<F>(callback));
  }
  /// Register a callback invoked when the port transitions from disconnected to connected.
  template<typename F> void add_on_connect_callback(F &&callback) {
    this->connect_callback_.add(std::forward<F>(callback));
  }
  /// Register a callback invoked when the port transitions from connected to disconnected.
  template<typename F> void add_on_disconnect_callback(F &&callback) {
    this->disconnect_callback_.add(std::forward<F>(callback));
  }

  /// Forward every message received on this port out of `target`. Forwarded messages are only sent: they are
  /// never received by `target`, so A <-> B thru does not loop.
  void add_thru_target(MidiPort *target);

  /// True while the port is connected / ready. Transports update this via set_connected_().
  virtual bool is_connected() const { return this->connected_; }

  /// Warn and drop an out-of-range TX action parameter (increments stats_.tx_dropped).
  void drop_out_of_range_tx(const char *action, const char *field, int32_t value);

  // ---- Configuration ----

  /// Port YAML ID string (string literal set from codegen) for dump_config().
  void set_port_id(const char *id) { this->port_id_ = id; }
  const char *get_port_id() const { return this->port_id_; }
  void set_rx_enabled(bool enabled) { this->rx_enabled_ = enabled; }
  bool get_rx_enabled() const { return this->rx_enabled_; }
  void set_tx_enabled(bool enabled) { this->tx_enabled_ = enabled; }
  bool get_tx_enabled() const { return this->tx_enabled_; }
  /// Largest SysEx message kept, including F0 and F7. Set before setup.
  void set_sysex_max_length(uint16_t length) { this->sysex_max_length_ = length; }
  uint16_t get_sysex_max_length() const { return this->sysex_max_length_; }
  void set_note_on_velocity_zero_as_note_off(bool value) { this->velocity_zero_as_note_off_ = value; }
  bool get_note_on_velocity_zero_as_note_off() const { return this->velocity_zero_as_note_off_; }
  void set_allow_thru_echo(bool value) { this->allow_thru_echo_ = value; }
  bool get_allow_thru_echo() const { return this->allow_thru_echo_; }

  const MidiPortStats &get_stats() const { return this->stats_; }
  const MidiParserStats &get_rx_parser_stats() const { return this->rx_parser_.stats(); }

 protected:
  /// Implemented by the transport: put one message on the wire. `msg` is always valid. SysEx views are only
  /// valid during the call.
  virtual void send_message_(const MidiMessage &msg) = 0;

  /// Call from the transport's setup(). Allocates the parser buffers.
  void setup_midi_port_();
  /// Call from the transport's dump_config().
  void dump_midi_port_config_(const char *tag) const;

  /// Stream transports: feed received bytes through the receive parser.
  void receive_byte_(uint8_t byte) { this->receive_bytes_(&byte, 1); }
  void receive_bytes_(const uint8_t *data, size_t length);
  /// Packet transports with whole messages: dispatch directly, skipping the parser.
  /// `origin` is the port the message first came from (default: this port); indirect thru does not send back to
  /// it unless the target port enables `allow_thru_echo`.
  void receive_message_(const MidiMessage &msg, const MidiPort *origin = nullptr);

  /// While a forwarded message is being sent by this port: the port it was first received on, else nullptr.
  /// A loopback port passes it on to receive_message_() so the message is not forwarded back to its origin.
  const MidiPort *get_forward_origin_() const { return this->forward_origin_; }

  /// Update connection state and fire on_connect / on_disconnect callbacks on transitions.
  void set_connected_(bool connected);

  void dispatch_(const MidiMessage &msg, const MidiPort *origin);

  class RxListener : public MidiParserListener {
   public:
    explicit RxListener(MidiPort *port) : port_(port) {}
    void on_midi_message(const MidiMessage &msg) override { this->port_->dispatch_(msg, this->port_); }

   protected:
    MidiPort *port_;
  };
  class TxListener : public MidiParserListener {
   public:
    explicit TxListener(MidiPort *port) : port_(port) {}
    void on_midi_message(const MidiMessage &msg) override;

   protected:
    MidiPort *port_;
  };

  RxListener rx_listener_;
  TxListener tx_listener_;
  MidiParser rx_parser_;
  MidiParser tx_parser_;
  std::unique_ptr<uint8_t[]> rx_sysex_buffer_;
  std::unique_ptr<uint8_t[]> tx_sysex_buffer_;
  CallbackManager<void(const MidiMessage &)> message_callback_;
  CallbackManager<void()> connect_callback_;
  CallbackManager<void()> disconnect_callback_;
  std::vector<MidiPort *> thru_targets_;
  const MidiPort *forward_origin_{nullptr};
  static const MidiPort *active_dispatch_origin_;
  const char *port_id_{nullptr};
  MidiPortStats stats_{};
  uint16_t sysex_max_length_{DEFAULT_SYSEX_MAX_LENGTH};
  bool connected_{false};
  bool rx_enabled_{true};
  bool tx_enabled_{true};
  bool velocity_zero_as_note_off_{true};
  bool allow_thru_echo_{false};
  bool in_dispatch_{false};
  bool in_tx_parse_{false};
};

}  // namespace esphome::midi
