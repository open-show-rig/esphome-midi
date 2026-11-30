// Host check of the ESPHome glue: compiled (and run) against ESPHome core headers with USE_HOST.
// Instantiates every trigger, action and helper so template errors show up without a full ESPHome build.

#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <vector>

#include "automation.h"
#include "midi_port.h"
#include "midi_rx_queue.h"
#include "test_main.h"

using namespace esphome::midi;
using esphome::Automation;
using esphome::Trigger;

namespace {

/// Minimal stand-in for esphome::LambdaAction (whose header pulls in the whole Application).
template<typename... Ts> class LambdaAction : public esphome::Action<Ts...> {
 public:
  explicit LambdaAction(std::function<void(Ts...)> &&f) : f_(std::move(f)) {}
  void play(const Ts &...x) override { this->f_(x...); }

 protected:
  std::function<void(Ts...)> f_;
};

/// A port whose transport records what it sends. With `loopback`, it behaves like a virtual port in loopback
/// mode: sent messages are received again.
class TestPort : public MidiPort {
 public:
  TestPort() { this->setup_midi_port_(); }
  /// Re-allocate the buffers after changing sysex_max_length.
  void resetup() { this->setup_midi_port_(); }
  void set_connected(bool connected) { this->set_connected_(connected); }
  void receive(std::initializer_list<uint8_t> bytes) {
    const std::vector<uint8_t> v(bytes);
    this->receive_bytes_(v.data(), v.size());
  }
  void receive(const uint8_t *data, size_t len) { this->receive_bytes_(data, len); }
  std::vector<MidiMessage> sent;
  std::vector<std::vector<uint8_t>> sent_sysex;
  bool loopback{false};

 protected:
  void send_message_(const MidiMessage &msg) override {
    this->sent.push_back(msg);
    if (msg.is_sysex())
      this->sent_sysex.emplace_back(msg.sysex_data, msg.sysex_data + msg.sysex_length);
    if (this->loopback)
      this->receive_message_(msg, this->get_forward_origin_());
  }
};

/// Attaches an automation to a trigger and records each call.
template<typename... Ts> class Probe {
 public:
  explicit Probe(Trigger<Ts...> *trigger) : automation_(trigger) {
    this->action_ = std::make_unique<LambdaAction<Ts...>>([this](Ts... x) {
      this->count++;
      this->last = std::vector<long>{static_cast<long>(x)...};
    });
    this->automation_.add_action(this->action_.get());
  }
  int count{0};
  std::vector<long> last;

 private:
  Automation<Ts...> automation_;
  std::unique_ptr<LambdaAction<Ts...>> action_;
};

}  // namespace

TEST(port_thru_is_send_only) {
  TestPort a, b;
  a.add_thru_target(&b);
  a.receive({0x90, 60, 100});
  CHECK_EQ(b.sent.size(), 1);
  CHECK_EQ(a.sent.size(), 0);
  CHECK_EQ(b.get_stats().rx_messages, 0);
  CHECK_EQ(a.get_stats().rx_messages, 1);
}

TEST(port_thru_both_ways_does_not_loop) {
  TestPort a, b;
  a.add_thru_target(&b);
  b.add_thru_target(&a);
  a.receive({0x90, 60, 100});
  CHECK_EQ(b.sent.size(), 1);
  CHECK_EQ(a.sent.size(), 0);
}

TEST(port_thru_never_back_to_origin) {
  // uart -> bus (loopback) -> {uart, other}: the bus must not send the message back out of uart.
  TestPort uart, bus, other;
  bus.loopback = true;
  uart.add_thru_target(&bus);
  bus.add_thru_target(&uart);
  bus.add_thru_target(&other);
  uart.receive({0xB0, 7, 99});
  CHECK_EQ(bus.sent.size(), 1);
  CHECK_EQ(bus.get_stats().rx_messages, 1);
  CHECK_EQ(other.sent.size(), 1);
  CHECK_EQ(uart.sent.size(), 0);
  // A message sent to the bus by an action (no origin) goes everywhere.
  bus.send(MidiMessage::note_on(1, 1, 1));
  CHECK_EQ(uart.sent.size(), 1);
  CHECK_EQ(other.sent.size(), 2);
}

TEST(port_direct_self_thru) {
  // Direct self-thru works even when allow_thru_echo is false, and a shared loopback bus does not echo a second copy.
  TestPort din, bus, other;
  bus.loopback = true;
  din.add_thru_target(&din);
  din.add_thru_target(&bus);
  bus.add_thru_target(&din);
  bus.add_thru_target(&other);
  din.receive({0x90, 60, 100});
  CHECK_EQ(din.sent.size(), 1);
  CHECK_EQ(other.sent.size(), 1);
  CHECK_EQ(din.get_stats().dropped_reentrant, 0);
}

TEST(port_thru_allow_echo_back_to_origin) {
  // Opting into allow_thru_echo on a single port lets a loopback hub echo back to that port while still
  // protecting other ports on the same hub.
  TestPort din, ble, bus, other;
  bus.loopback = true;
  din.set_allow_thru_echo(true);
  din.add_thru_target(&bus);
  ble.add_thru_target(&bus);
  bus.add_thru_target(&din);
  bus.add_thru_target(&ble);
  bus.add_thru_target(&other);

  din.receive({0xB0, 7, 99});
  CHECK_EQ(din.sent.size(), 1);
  CHECK_EQ(ble.sent.size(), 1);
  CHECK_EQ(other.sent.size(), 1);

  ble.receive({0x90, 64, 80});
  CHECK_EQ(din.sent.size(), 2);
  CHECK_EQ(ble.sent.size(), 1);  // ble has allow_thru_echo == false: still protected
  CHECK_EQ(other.sent.size(), 2);

  // Even with allow_thru_echo on a loopback cycle, in_dispatch_ prevents infinite recursion.
  TestPort loop_a, loop_b;
  loop_a.loopback = true;
  loop_b.loopback = true;
  loop_a.set_allow_thru_echo(true);
  loop_a.add_thru_target(&loop_b);
  loop_b.add_thru_target(&loop_a);
  loop_a.receive({0xC0, 3});
  CHECK_EQ(loop_a.get_stats().rx_messages, 1);
  CHECK_EQ(loop_b.get_stats().rx_messages, 1);
  CHECK_EQ(loop_a.get_stats().dropped_reentrant, 1);
}

TEST(port_reentrant_dispatch_is_dropped) {
  TestPort a;
  a.loopback = true;
  a.add_on_message_callback([&a](const MidiMessage &msg) { a.send(msg); });
  a.receive({0x90, 60, 100});
  CHECK_EQ(a.sent.size(), 1);
  CHECK_EQ(a.get_stats().rx_messages, 1);
  CHECK_EQ(a.get_stats().dropped_reentrant, 1);

  TestPort b;
  const uint8_t more[] = {0x90, 1, 1};
  b.add_on_message_callback([&b, &more](const MidiMessage &) { b.inject(more, sizeof(more)); });
  b.receive({0x90, 60, 100});
  CHECK_EQ(b.get_stats().rx_messages, 1);
  CHECK_EQ(b.get_stats().dropped_reentrant, 1);
}

TEST(port_velocity_zero_note_on) {
  TestPort port;
  NoteOnTrigger on(&port);
  NoteOffTrigger off(&port);
  Probe<uint8_t, uint8_t, uint8_t> p_on(&on), p_off(&off);
  int raw = 0;
  port.add_on_message_callback([&raw](const MidiMessage &msg) {
    if (msg.type() == MidiType::NoteOn)
      raw++;
  });
  port.receive({0x90, 60, 0});
  CHECK_EQ(p_on.count, 0);
  CHECK_EQ(p_off.count, 1);
  CHECK((p_off.last == std::vector<long>{1, 60, 0}));
  CHECK_EQ(raw, 1);  // on_message sees the raw note-on

  port.set_note_on_velocity_zero_as_note_off(false);
  port.receive({0x90, 61, 0});
  CHECK_EQ(p_on.count, 1);
  CHECK_EQ(p_off.count, 1);
}

TEST(port_trigger_filters) {
  TestPort port;
  ControlChangeTrigger cc(&port);
  cc.set_channel_mask((1 << 0) | (1 << 9));  // channels 1 and 10
  cc.add_data1(7);
  cc.add_data1(100);
  Probe<uint8_t, uint8_t, uint8_t> p(&cc);
  port.receive({0xB0, 7, 1, 0xB9, 100, 2, 0xB1, 7, 3, 0xB0, 8, 4});
  CHECK_EQ(p.count, 2);
  CHECK((p.last == std::vector<long>{10, 100, 2}));

  RealtimeTrigger rt(&port);
  rt.set_type_mask(1 << (0xFA - 0xF8));  // start only
  Probe<MidiType> pr(&rt);
  port.receive({0xF8, 0xFA, 0xFC});
  CHECK_EQ(pr.count, 1);
  CHECK((pr.last == std::vector<long>{0xFA}));

  PitchBendTrigger pb(&port);
  Probe<uint8_t, int16_t> ppb(&pb);
  port.receive({0xE3, 0x00, 0x00});
  CHECK((ppb.last == std::vector<long>{4, -8192}));
}

TEST(port_sysex_trigger_span) {
  TestPort port, dst;
  port.set_sysex_max_length(8);
  SysexTrigger sx(&port);
  std::vector<uint8_t> got;
  esphome::Automation<ByteSpan> automation(&sx);
  LambdaAction<ByteSpan> action([&got](ByteSpan d) { got.assign(d.begin(), d.end()); });
  SendSysexAction<ByteSpan> fwd(&dst);
  fwd.set_data_span_template([](ByteSpan data) -> ByteSpan { return data; });
  automation.add_action(&action);
  automation.add_action(&fwd);

  // Payload delivered without F0/F7; forwarding via send_sysex re-adds F0/F7.
  port.receive({0xF0, 0x7D, 0x01, 0xF7});
  CHECK((got == std::vector<uint8_t>{0x7D, 0x01}));
  CHECK_EQ(dst.sent_sysex.size(), 1);
  if (dst.sent_sysex.size() == 1)
    CHECK((dst.sent_sysex[0] == std::vector<uint8_t>{0xF0, 0x7D, 0x01, 0xF7}));

  // Empty SysEx (F0 F7): trigger gets an empty span, and forwarding sends F0 F7.
  port.receive({0xF0, 0xF7});
  CHECK(got.empty());
  CHECK_EQ(dst.sent_sysex.size(), 2);
  if (dst.sent_sysex.size() == 2)
    CHECK((dst.sent_sysex[1] == std::vector<uint8_t>{0xF0, 0xF7}));
}

TEST(port_send_bytes) {
  TestPort port;
  const uint8_t bytes[] = {0x90, 60, 100, 62, 100, 0xF0, 1, 2};
  port.send_bytes(bytes, sizeof(bytes));
  CHECK_EQ(port.sent.size(), 2);
  const uint8_t rest[] = {3, 0xF7, 0xF8};
  port.send_bytes(rest, sizeof(rest));
  CHECK_EQ(port.sent.size(), 4);
  CHECK_EQ(port.sent_sysex.size(), 1);
  if (port.sent_sysex.size() == 1)
    CHECK((port.sent_sysex[0] == std::vector<uint8_t>{0xF0, 1, 2, 3, 0xF7}));
  CHECK_EQ(port.get_stats().tx_messages, 4);
}

TEST(port_send_sysex_framing_and_limits) {
  TestPort port;
  port.set_sysex_max_length(6);
  port.resetup();
  const uint8_t no_frame[] = {1, 2, 3};
  port.send_sysex(no_frame, sizeof(no_frame));
  const uint8_t only_end[] = {4, 0xF7};
  port.send_sysex(only_end, sizeof(only_end));
  const uint8_t only_start[] = {0xF0, 5};
  port.send_sysex(only_start, sizeof(only_start));
  CHECK_EQ(port.sent_sysex.size(), 3);
  if (port.sent_sysex.size() == 3) {
    CHECK((port.sent_sysex[0] == std::vector<uint8_t>{0xF0, 1, 2, 3, 0xF7}));
    CHECK((port.sent_sysex[1] == std::vector<uint8_t>{0xF0, 4, 0xF7}));
    CHECK((port.sent_sysex[2] == std::vector<uint8_t>{0xF0, 5, 0xF7}));
  }
  // Too long to frame in the TX buffer: dropped and counted.
  const uint8_t long_unframed[] = {1, 2, 3, 4, 5, 6, 7};
  port.send_sysex(long_unframed, sizeof(long_unframed));
  CHECK_EQ(port.sent_sysex.size(), 3);
  CHECK_EQ(port.get_stats().tx_dropped, 1);
  // Already framed: sent from the caller's buffer, whatever its length.
  const uint8_t long_framed[] = {0xF0, 1, 2, 3, 4, 5, 6, 7, 0xF7};
  port.send_sysex(long_framed, sizeof(long_framed));
  CHECK_EQ(port.sent_sysex.size(), 4);
}

TEST(port_send_drops_invalid) {
  TestPort port;
  port.send(MidiMessage{});
  MidiMessage bad_sysex;
  bad_sysex.status = 0xF0;
  port.send(bad_sysex);
  CHECK_EQ(port.sent.size(), 0);
  CHECK_EQ(port.get_stats().tx_dropped, 2);
}

TEST(glue_triggers_instantiate) {
  TestPort port;
  MessageTrigger t1(&port);
  NoteOnTrigger t2(&port);
  NoteOffTrigger t3(&port);
  ControlChangeTrigger t4(&port);
  ProgramChangeTrigger t5(&port);
  PitchBendTrigger t6(&port);
  ChannelPressureTrigger t7(&port);
  PolyPressureTrigger t8(&port);
  SysexTrigger t9(&port);
  RealtimeTrigger t10(&port);
  t2.set_channel_mask(1);
  t2.add_data1(60);
  t10.set_type_mask(1);
  const uint8_t bytes[] = {0x90, 60, 100, 0xF0, 1, 0xF7, 0xF8};
  port.receive(bytes, sizeof(bytes));
  CHECK_EQ(port.get_stats().rx_messages, 3);
}

TEST(glue_actions_instantiate) {
  TestPort port;
  SendNoteOnAction<uint8_t> a1(&port);
  SendNoteOffAction<> a2(&port);
  SendControlChangeAction<> a3(&port);
  SendProgramChangeAction<> a4(&port);
  SendPitchBendAction<> a5(&port);
  SendChannelPressureAction<> a6(&port);
  SendPolyPressureAction<> a7(&port);
  SendRealtimeAction<> a8(&port);
  SendSysexAction<> a9(&port);
  SendRawAction<const MidiMessage &> a10(&port);
  InjectAction<> a11(&port);
  IsConnectedCondition<> c1(&port);

  a1.set_channel([](uint8_t) -> int32_t { return 2; });
  a1.set_note([](uint8_t x) -> int32_t { return x; });
  a1.set_velocity([](uint8_t) -> int32_t { return 100; });
  a1.play_complex(64);
  a5.set_channel([]() -> int32_t { return 1; });
  a5.set_value([]() -> int32_t { return -8192; });
  a5.play_complex();
  a8.set_type([]() -> MidiType { return MidiType::Start; });
  a8.play_complex();
  a9.set_data_static({0x01, 0x02});
  a9.play_complex();
  a10.set_data_template([](const MidiMessage &) -> std::vector<uint8_t> { return {0xC0, 5}; });
  a10.play_complex(MidiMessage{});
  CHECK(!c1.check());
  port.set_connected(true);
  CHECK(c1.check());

  CHECK_EQ(port.sent.size(), 5);
  if (port.sent.size() == 5) {
    CHECK(port.sent[0].status == 0x91 && port.sent[0].data1 == 64 && port.sent[0].data2 == 100);
    CHECK_EQ(port.sent[1].pitch_bend(), -8192);
    CHECK(port.sent[2].type() == MidiType::Start);
    CHECK(port.sent[3].is_sysex());
    CHECK(port.sent[4].status == 0xC0 && port.sent[4].data1 == 5);
  }
  CHECK_EQ(port.sent_sysex.size(), 1);
  if (port.sent_sysex.size() == 1)
    CHECK((port.sent_sysex[0] == std::vector<uint8_t>{0xF0, 0x01, 0x02, 0xF7}));
}

TEST(glue_send_message_action) {
  TestPort src, dst;
  // Unchanged forward (including SysEx) from on_message.
  MessageTrigger trig(&src);
  SendMessageAction<const MidiMessage &> fwd(&dst);
  fwd.set_base_message([](const MidiMessage &msg) -> MidiMessage { return msg; });
  esphome::Automation<const MidiMessage &> auto_fwd(&trig);
  auto_fwd.add_action(&fwd);

  // Channel + data2 override from on_message (second action on the same automation).
  SendMessageAction<const MidiMessage &> remap(&dst);
  remap.set_base_message([](const MidiMessage &msg) -> MidiMessage { return msg; });
  remap.set_channel([](const MidiMessage &) -> int32_t { return 5; });
  remap.set_data2([](const MidiMessage &) -> int32_t { return 120; });
  auto_fwd.add_action(&remap);

  src.receive({0x90, 60, 100, 0xF0, 0x7D, 0x01, 0xF7});
  CHECK_EQ(dst.sent.size(), 4);
  if (dst.sent.size() == 4) {
    // Original NoteOn forwarded unchanged
    CHECK(dst.sent[0].status == 0x90 && dst.sent[0].data1 == 60 && dst.sent[0].data2 == 100);
    // Remapped NoteOn: ch 5, note 60, vel 120
    CHECK(dst.sent[1].status == 0x94 && dst.sent[1].data1 == 60 && dst.sent[1].data2 == 120);
    // SysEx forwarded intact (channel override ignored for non-channel messages)
    CHECK(dst.sent[2].is_sysex());
    CHECK(dst.sent[3].is_sysex());
  }
  CHECK_EQ(dst.sent_sysex.size(), 2);

  // Standalone SendMessageAction (no base_message, built from type/channel/data1/data2).
  SendMessageAction<> standalone(&dst);
  standalone.set_type([]() -> MidiType { return MidiType::ControlChange; });
  standalone.set_channel([]() -> int32_t { return 3; });
  standalone.set_data1([]() -> int32_t { return 7; });
  standalone.set_data2([]() -> int32_t { return 99; });
  standalone.play_complex();
  CHECK_EQ(dst.sent.size(), 5);
  if (dst.sent.size() == 5) {
    CHECK(dst.sent[4].status == 0xB2 && dst.sent[4].data1 == 7 && dst.sent[4].data2 == 99);
  }
}

TEST(glue_preserve_origin) {
  // din -> (on_message -> midi.send with preserve_origin=true) -> out_bus (loopback, thru=[din, other]):
  // din does NOT receive an echo back unless allow_thru_echo is true.
  TestPort din, out_bus, other;
  out_bus.loopback = true;
  out_bus.add_thru_target(&din);
  out_bus.add_thru_target(&other);

  MessageTrigger trig(&din);
  SendMessageAction<const MidiMessage &> fwd(&out_bus);
  fwd.set_base_message([](const MidiMessage &msg) -> MidiMessage { return msg; });
  fwd.set_preserve_origin(true);
  esphome::Automation<const MidiMessage &> a_fwd(&trig);
  a_fwd.add_action(&fwd);

  din.receive({0x90, 60, 100});
  CHECK_EQ(other.sent.size(), 1);
  CHECK_EQ(din.sent.size(), 0);  // origin preserved -> skipped by out_bus thru

  // With preserve_origin=false (e.g. modified message or explicit override), origin is cleared so din receives it.
  fwd.set_preserve_origin(false);
  din.receive({0x90, 62, 100});
  CHECK_EQ(other.sent.size(), 2);
  CHECK_EQ(din.sent.size(), 1);

  // Two-hop virtual bus chain (din -> thru -> in_bus -> SendMessageAction(preserve_origin=true) -> out_bus):
  // active_dispatch_origin_ still carries &din across in_bus into out_bus.
  TestPort din2, in_bus, out_bus2, other2;
  in_bus.loopback = true;
  out_bus2.loopback = true;
  din2.add_thru_target(&in_bus);
  out_bus2.add_thru_target(&din2);
  out_bus2.add_thru_target(&other2);

  MessageTrigger trig2(&in_bus);
  SendMessageAction<const MidiMessage &> fwd2(&out_bus2);
  fwd2.set_base_message([](const MidiMessage &msg) -> MidiMessage { return msg; });
  fwd2.set_preserve_origin(true);
  esphome::Automation<const MidiMessage &> a_fwd2(&trig2);
  a_fwd2.add_action(&fwd2);

  din2.receive({0xB0, 7, 50});
  CHECK_EQ(other2.sent.size(), 1);
  CHECK_EQ(din2.sent.size(), 0);  // origin &din2 survived the hop through in_bus!

  // Opting din2 into allow_thru_echo allows the echo back out din2.
  din2.set_allow_thru_echo(true);
  din2.receive({0xB0, 7, 51});
  CHECK_EQ(other2.sent.size(), 2);
  CHECK_EQ(din2.sent.size(), 1);

  // Direct send with preserve_origin=true to a non-loopback target still sends (origin is enforced only on thru).
  TestPort direct;
  MessageTrigger trig3(&direct);
  SendMessageAction<const MidiMessage &> direct_send(&direct);
  direct_send.set_base_message([](const MidiMessage &msg) -> MidiMessage { return msg; });
  direct_send.set_preserve_origin(true);
  esphome::Automation<const MidiMessage &> a_direct(&trig3);
  a_direct.add_action(&direct_send);
  direct.receive({0xC0, 4});
  CHECK_EQ(direct.sent.size(), 1);
  CHECK(MidiPort::current_dispatch_origin() == nullptr);
}

TEST(glue_rx_queue) {
  MidiRxQueue<3, 4> q;
  const uint8_t data[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  CHECK(q.push(data, 10));  // 3 chunks: 4 + 4 + 2
  CHECK(!q.push(data, 1));  // full
  CHECK_EQ(q.get_and_reset_overflow_count(), 1);
  std::vector<uint8_t> got;
  const size_t n = q.drain([&](const uint8_t *d, size_t len) { got.insert(got.end(), d, d + len); });
  CHECK_EQ(n, 3);
  CHECK((got == std::vector<uint8_t>(data, data + 10)));
  CHECK(q.empty());
  // Every chunk is back in the free list: the full capacity is usable again.
  const uint8_t twelve[12] = {};
  CHECK(q.push(twelve, sizeof(twelve)));
  got.clear();
  q.drain([&](const uint8_t *d, size_t len) { got.insert(got.end(), d, d + len); });
  CHECK_EQ(got.size(), 12);
}

TEST(glue_port_direction_and_id) {
  TestPort rx_only;
  rx_only.set_port_id("rx_only");
  rx_only.set_tx_enabled(false);
  rx_only.resetup();
  CHECK(std::strcmp(rx_only.get_port_id(), "rx_only") == 0);
  CHECK(rx_only.get_rx_enabled());
  CHECK(!rx_only.get_tx_enabled());

  rx_only.send(MidiMessage::note_on(1, 60, 100));
  const uint8_t raw[] = {0x90, 0x3C, 0x64};
  rx_only.send_bytes(raw, sizeof(raw));
  const uint8_t sx[] = {0x7D, 0x01};
  rx_only.send_sysex(sx, sizeof(sx));
  CHECK_EQ(rx_only.sent.size(), 0);
  CHECK_EQ(rx_only.get_stats().tx_messages, 0);
  CHECK_EQ(rx_only.get_stats().tx_dropped, 3);

  TestPort tx_only;
  tx_only.set_port_id("tx_only");
  tx_only.set_rx_enabled(false);
  tx_only.resetup();
  CHECK(!tx_only.get_rx_enabled());
  CHECK(tx_only.get_tx_enabled());

  int rx_count = 0;
  tx_only.add_on_message_callback([&](const MidiMessage &) { rx_count++; });
  tx_only.receive({0x90, 0x3C, 0x64});
  tx_only.inject(MidiMessage::note_on(1, 60, 100));
  CHECK_EQ(rx_count, 0);
  CHECK_EQ(tx_only.get_stats().rx_messages, 0);

  tx_only.send(MidiMessage::note_on(1, 60, 100));
  CHECK_EQ(tx_only.sent.size(), 1);
  CHECK_EQ(tx_only.get_stats().tx_messages, 1);
}

TEST(glue_out_of_range_actions_drop) {
  TestPort port;
  // Transpose up/down past MIDI bounds drops silently instead of clamping to 127 or 0.
  SendNoteOnAction<uint8_t> up(&port);
  up.set_channel([](uint8_t) -> int32_t { return 1; });
  up.set_note([](uint8_t n) -> int32_t { return static_cast<int32_t>(n) + 12; });
  up.set_velocity([](uint8_t) -> int32_t { return 100; });
  up.play_complex(120);  // 132 -> dropped
  up.play_complex(60);   // 72 -> sent

  SendNoteOnAction<uint8_t> down(&port);
  down.set_channel([](uint8_t) -> int32_t { return 1; });
  down.set_note([](uint8_t n) -> int32_t { return static_cast<int32_t>(n) - 12; });
  down.set_velocity([](uint8_t) -> int32_t { return 100; });
  down.play_complex(5);  // -7 -> dropped

  SendPitchBendAction<> pb(&port);
  pb.set_channel([]() -> int32_t { return 1; });
  pb.set_value([]() -> int32_t { return 9000; });  // out of range -> dropped
  pb.play_complex();

  SendMessageAction<> sm(&port);
  sm.set_type([]() -> MidiType { return MidiType::ControlChange; });
  sm.set_channel([]() -> int32_t { return 17; });  // out of range -> dropped
  sm.set_data1([]() -> int32_t { return 7; });
  sm.set_data2([]() -> int32_t { return 64; });
  sm.play_complex();

  SendMessageAction<> sm2(&port);
  sm2.set_type([]() -> MidiType { return MidiType::ControlChange; });
  sm2.set_channel([]() -> int32_t { return 1; });
  sm2.set_data1([]() -> int32_t { return 7; });
  sm2.set_data2([]() -> int32_t { return 200; });  // out of range -> dropped
  sm2.play_complex();

  CHECK_EQ(port.sent.size(), 1);
  if (port.sent.size() == 1)
    CHECK_EQ(port.sent[0].note(), 72);
  CHECK_EQ(port.get_stats().tx_messages, 1);
  CHECK_EQ(port.get_stats().tx_dropped, 5);
}

TEST(glue_connect_disconnect_triggers) {
  TestPort port;
  ConnectTrigger on_conn(&port);
  DisconnectTrigger on_disc(&port);
  IsConnectedCondition<> cond(&port);
  int connects = 0;
  int disconnects = 0;
  esphome::Automation<> a_conn(&on_conn);
  LambdaAction<> l_conn([&]() { connects++; });
  a_conn.add_action(&l_conn);
  esphome::Automation<> a_disc(&on_disc);
  LambdaAction<> l_disc([&]() { disconnects++; });
  a_disc.add_action(&l_disc);

  CHECK(!cond.check());
  port.set_connected(false);  // no transition
  CHECK_EQ(connects, 0);
  CHECK_EQ(disconnects, 0);

  port.set_connected(true);
  port.set_connected(true);  // duplicate ignored
  CHECK(cond.check());
  CHECK_EQ(connects, 1);
  CHECK_EQ(disconnects, 0);

  port.set_connected(false);
  port.set_connected(false);  // duplicate ignored
  CHECK(!cond.check());
  CHECK_EQ(connects, 1);
  CHECK_EQ(disconnects, 1);
}
