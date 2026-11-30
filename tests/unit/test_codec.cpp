#include <cstring>
#include <initializer_list>
#include <vector>

#include "midi_encoder.h"
#include "midi_message.h"
#include "midi_parser.h"
#include "test_main.h"

using esphome::midi::MidiEncoder;
using esphome::midi::MidiMessage;
using esphome::midi::MidiParser;
using esphome::midi::MidiParserListener;
using esphome::midi::MidiStreamEncoder;
using esphome::midi::MidiType;
using esphome::midi::midi_message_length;

namespace {

struct Received {
  MidiMessage msg;
  std::vector<uint8_t> sysex;  // copy of the view
};

class Recorder : public MidiParserListener {
 public:
  explicit Recorder(size_t sysex_capacity = 64) : buffer_(sysex_capacity) {
    this->parser.set_listener(this);
    this->parser.set_sysex_buffer(sysex_capacity ? this->buffer_.data() : nullptr, sysex_capacity);
  }
  void on_midi_message(const MidiMessage &msg) override {
    Received r{msg, {}};
    if (msg.is_sysex())
      r.sysex.assign(msg.sysex_data, msg.sysex_data + msg.sysex_length);
    this->got.push_back(r);
  }
  void feed(std::initializer_list<uint8_t> bytes) {
    for (uint8_t b : bytes)
      this->parser.feed(b);
  }

  MidiParser parser;
  std::vector<Received> got;

 private:
  std::vector<uint8_t> buffer_;
};

bool is_msg(const MidiMessage &m, uint8_t status, uint8_t d1 = 0, uint8_t d2 = 0) {
  return m.status == status && m.data1 == d1 && m.data2 == d2;
}

}  // namespace

// ---------------- MidiMessage ----------------

TEST(message_lengths) {
  CHECK_EQ(midi_message_length(0x90), 3);
  CHECK_EQ(midi_message_length(0x8F), 3);
  CHECK_EQ(midi_message_length(0xA0), 3);
  CHECK_EQ(midi_message_length(0xB5), 3);
  CHECK_EQ(midi_message_length(0xC0), 2);
  CHECK_EQ(midi_message_length(0xD3), 2);
  CHECK_EQ(midi_message_length(0xE0), 3);
  CHECK_EQ(midi_message_length(0xF0), 0);
  CHECK_EQ(midi_message_length(0xF1), 2);
  CHECK_EQ(midi_message_length(0xF2), 3);
  CHECK_EQ(midi_message_length(0xF3), 2);
  CHECK_EQ(midi_message_length(0xF4), 0);
  CHECK_EQ(midi_message_length(0xF5), 0);
  CHECK_EQ(midi_message_length(0xF6), 1);
  CHECK_EQ(midi_message_length(0xF7), 0);
  CHECK_EQ(midi_message_length(0xF8), 1);
  CHECK_EQ(midi_message_length(0xF9), 0);
  CHECK_EQ(midi_message_length(0xFA), 1);
  CHECK_EQ(midi_message_length(0xFD), 0);
  CHECK_EQ(midi_message_length(0xFF), 1);
  CHECK_EQ(midi_message_length(0x40), 0);
}

TEST(message_factories_and_accessors) {
  auto m = MidiMessage::note_on(10, 60, 100);
  CHECK_EQ(m.status, 0x99);
  CHECK(m.type() == MidiType::NoteOn);
  CHECK_EQ(m.channel(), 10);
  CHECK_EQ(m.note(), 60);
  CHECK_EQ(m.velocity(), 100);
  CHECK_EQ(m.group, 0);
  CHECK(m.is_channel_message());
  CHECK(!m.is_realtime());
  CHECK(!m.is_system_common());
  CHECK(m.is_note_on());

  m = MidiMessage::note_on(1, 60, 0);
  CHECK(!m.is_note_on());
  CHECK(m.is_note_off());
  CHECK(!m.is_note_off(false));

  m = MidiMessage::note_off(16, 1);
  CHECK_EQ(m.status, 0x8F);
  CHECK_EQ(m.velocity(), 0);
  CHECK(m.is_note_off(false));

  m = MidiMessage::control_change(2, 7, 99);
  CHECK_EQ(m.status, 0xB1);
  CHECK_EQ(m.control(), 7);
  CHECK_EQ(m.value(), 99);

  m = MidiMessage::program_change(3, 42);
  CHECK_EQ(m.status, 0xC2);
  CHECK_EQ(m.program(), 42);

  m = MidiMessage::channel_pressure(4, 77);
  CHECK(m.type() == MidiType::ChannelPressure);
  CHECK(m.type() == MidiType::AfterTouchChannel);
  CHECK_EQ(m.pressure(), 77);

  m = MidiMessage::poly_pressure(5, 61, 33);
  CHECK(m.type() == MidiType::PolyPressure);
  CHECK_EQ(m.note(), 61);
  CHECK_EQ(m.pressure(), 33);

  m = MidiMessage::song_select(5);
  CHECK(m.is_system_common());
  CHECK_EQ(m.channel(), 0);
  CHECK_EQ(m.song_number(), 5);

  m = MidiMessage::tune_request();
  CHECK_EQ(m.status, 0xF6);
  CHECK(m.is_system_common());

  m = MidiMessage::time_code_quarter_frame(0x35);
  CHECK(is_msg(m, 0xF1, 0x35));
}

TEST(message_range_validation) {
  CHECK(!MidiMessage::note_on(0, 60, 100).is_valid());
  CHECK(!MidiMessage::note_on(17, 60, 100).is_valid());
  CHECK(!MidiMessage::note_on(1, -1, 100).is_valid());
  CHECK(!MidiMessage::note_on(1, 128, 100).is_valid());
  CHECK(!MidiMessage::note_on(1, 60, -1).is_valid());
  CHECK(!MidiMessage::note_on(1, 60, 255).is_valid());
  CHECK(!MidiMessage::control_change(17, 1, 1).is_valid());
  CHECK(!MidiMessage::program_change(1, 128).is_valid());
  CHECK(!MidiMessage::channel_pressure(1, -5).is_valid());
  CHECK(!MidiMessage::poly_pressure(1, 60, 200).is_valid());
  CHECK(!MidiMessage::song_position(-1).is_valid());
  CHECK(!MidiMessage::song_position(16384).is_valid());
  CHECK(!MidiMessage::song_select(-1).is_valid());
  CHECK(!MidiMessage::song_select(128).is_valid());
  CHECK(!MidiMessage::time_code_quarter_frame(128).is_valid());
}

TEST(message_pitch_bend) {
  CHECK_EQ(MidiMessage::pitch_bend(1, 0).pitch_bend(), 0);
  auto m = MidiMessage::pitch_bend(1, 0);
  CHECK(is_msg(m, 0xE0, 0x00, 0x40));
  CHECK_EQ(MidiMessage::pitch_bend(1, -8192).pitch_bend(), -8192);
  CHECK(is_msg(MidiMessage::pitch_bend(1, -8192), 0xE0, 0, 0));
  CHECK_EQ(MidiMessage::pitch_bend(1, 8191).pitch_bend(), 8191);
  CHECK(is_msg(MidiMessage::pitch_bend(1, 8191), 0xE0, 0x7F, 0x7F));
  CHECK(!MidiMessage::pitch_bend(1, -8193).is_valid());
  CHECK(!MidiMessage::pitch_bend(1, 8192).is_valid());
  CHECK(!MidiMessage::pitch_bend(0, 0).is_valid());
  CHECK_EQ(MidiMessage::pitch_bend(1, 1234).pitch_bend(), 1234);
}

TEST(message_song_position) {
  auto m = MidiMessage::song_position(300);
  CHECK(is_msg(m, 0xF2, 300 & 0x7F, 300 >> 7));
  CHECK_EQ(m.song_position(), 300);
}

TEST(message_realtime_factory) {
  CHECK(MidiMessage::realtime(MidiType::Clock).is_realtime());
  CHECK_EQ(MidiMessage::realtime(MidiType::Stop).status, 0xFC);
  CHECK(!MidiMessage::realtime(MidiType::NoteOn).is_valid());
  CHECK(!MidiMessage::realtime(MidiType::UndefinedF9).is_valid());
}

TEST(message_sysex_factory) {
  const uint8_t good[] = {0xF0, 0x7E, 0x01, 0xF7};
  auto m = MidiMessage::sysex(good, sizeof(good));
  CHECK(m.is_sysex());
  CHECK(m.is_valid());
  CHECK_EQ(m.sysex_length, 4);
  const uint8_t bad[] = {0x7E, 0x01};
  CHECK(!MidiMessage::sysex(bad, sizeof(bad)).is_valid());
  CHECK(!MidiMessage::sysex(good, 3).is_valid());
  CHECK(!MidiMessage::sysex(nullptr, 0).is_valid());
}

// ---------------- MidiParser ----------------

TEST(parser_basic_channel_messages) {
  Recorder r;
  r.feed({0x90, 60, 100, 0xC3, 5, 0xE0, 0x00, 0x40, 0xD1, 9, 0xA2, 61, 3, 0xB0, 7, 99, 0x80, 60, 0});
  CHECK_EQ(r.got.size(), 7);
  CHECK(is_msg(r.got[0].msg, 0x90, 60, 100));
  CHECK(is_msg(r.got[1].msg, 0xC3, 5));
  CHECK_EQ(r.got[2].msg.pitch_bend(), 0);
  CHECK(is_msg(r.got[3].msg, 0xD1, 9));
  CHECK(is_msg(r.got[4].msg, 0xA2, 61, 3));
  CHECK(is_msg(r.got[5].msg, 0xB0, 7, 99));
  CHECK(is_msg(r.got[6].msg, 0x80, 60, 0));
  CHECK_EQ(r.parser.stats().messages, 7);
  CHECK_EQ(r.parser.stats().errors(), 0);
}

TEST(parser_running_status) {
  Recorder r;
  r.feed({0x90, 60, 100, 62, 101, 64, 0});
  CHECK_EQ(r.got.size(), 3);
  CHECK(is_msg(r.got[1].msg, 0x90, 62, 101));
  CHECK(is_msg(r.got[2].msg, 0x90, 64, 0));
  // Two-byte messages under running status
  r.got.clear();
  r.feed({0xC0, 1, 2, 3});
  CHECK_EQ(r.got.size(), 3);
  CHECK(is_msg(r.got[2].msg, 0xC0, 3));
}

TEST(parser_realtime_interleaved_mid_message) {
  Recorder r;
  r.feed({0x90, 0xF8, 60, 0xFA, 100, 62, 0xFE, 101});
  CHECK_EQ(r.got.size(), 5);
  CHECK(is_msg(r.got[0].msg, 0xF8));
  CHECK(is_msg(r.got[1].msg, 0xFA));
  CHECK(is_msg(r.got[2].msg, 0x90, 60, 100));
  CHECK(is_msg(r.got[3].msg, 0xFE));
  CHECK(is_msg(r.got[4].msg, 0x90, 62, 101));
  CHECK_EQ(r.parser.stats().errors(), 0);
}

TEST(parser_realtime_inside_sysex) {
  Recorder r;
  r.feed({0xF0, 0x7D, 0xF8, 0x01, 0xFF, 0x02, 0xF7});
  CHECK_EQ(r.got.size(), 3);
  CHECK(is_msg(r.got[0].msg, 0xF8));
  CHECK(is_msg(r.got[1].msg, 0xFF));
  CHECK(r.got[2].msg.is_sysex());
  CHECK((r.got[2].sysex == std::vector<uint8_t>{0xF0, 0x7D, 0x01, 0x02, 0xF7}));
  CHECK(!r.got[2].msg.sysex_truncated);
}

TEST(parser_sysex_terminated_by_f7) {
  Recorder r;
  r.feed({0xF0, 0x41, 0x10, 0x42, 0xF7});
  CHECK_EQ(r.got.size(), 1);
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 0x41, 0x10, 0x42, 0xF7}));
  CHECK_EQ(r.got[0].msg.sysex_length, 5);
  CHECK_EQ(r.parser.stats().sysex_unterminated, 0);
  CHECK(!r.parser.in_sysex());
}

TEST(parser_empty_sysex) {
  Recorder r;
  r.feed({0xF0, 0xF7});
  CHECK_EQ(r.got.size(), 1);
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 0xF7}));
}

TEST(parser_sysex_terminated_by_status) {
  Recorder r;
  r.feed({0xF0, 0x01, 0x02, 0x90, 60, 100});
  CHECK_EQ(r.got.size(), 2);
  CHECK(r.got[0].msg.is_sysex());
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 0x01, 0x02, 0xF7}));
  CHECK(is_msg(r.got[1].msg, 0x90, 60, 100));
  CHECK_EQ(r.parser.stats().sysex_unterminated, 1);

  // Ended by a system common message
  r.got.clear();
  r.feed({0xF0, 0x05, 0xF6});
  CHECK_EQ(r.got.size(), 2);
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 0x05, 0xF7}));
  CHECK(is_msg(r.got[1].msg, 0xF6));

  // Ended by a new SysEx
  r.got.clear();
  r.feed({0xF0, 0x01, 0xF0, 0x02, 0xF7});
  CHECK_EQ(r.got.size(), 2);
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 0x01, 0xF7}));
  CHECK((r.got[1].sysex == std::vector<uint8_t>{0xF0, 0x02, 0xF7}));
}

TEST(parser_sysex_cancels_running_status) {
  Recorder r;
  r.feed({0x90, 60, 100, 0xF0, 0x01, 0xF7, 62, 100});
  CHECK_EQ(r.got.size(), 2);
  CHECK_EQ(r.parser.stats().stray_data_bytes, 2);
}

TEST(parser_stray_data_bytes) {
  Recorder r;
  r.feed({0x10, 0x20, 0x30});
  CHECK_EQ(r.got.size(), 0);
  CHECK_EQ(r.parser.stats().stray_data_bytes, 3);
  CHECK_EQ(r.parser.stats().errors(), 3);
  r.feed({0x90, 1, 2});
  CHECK_EQ(r.got.size(), 1);
}

TEST(parser_undefined_status_bytes) {
  Recorder r;
  // F9 and FD are real-time: dropped without disturbing the message in progress
  r.feed({0x90, 0xF9, 60, 0xFD, 100});
  CHECK_EQ(r.got.size(), 1);
  CHECK(is_msg(r.got[0].msg, 0x90, 60, 100));
  CHECK_EQ(r.parser.stats().invalid_status_bytes, 2);
  // F4 and F5 are system common: dropped, and they cancel running status
  r.got.clear();
  r.feed({0xF4, 62, 100, 0xF5});
  CHECK_EQ(r.got.size(), 0);
  CHECK_EQ(r.parser.stats().invalid_status_bytes, 4);
  CHECK_EQ(r.parser.stats().stray_data_bytes, 2);
  // F9 inside SysEx is dropped too
  r.feed({0xF0, 0x01, 0xF9, 0x02, 0xF7});
  CHECK_EQ(r.got.size(), 1);
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 0x01, 0x02, 0xF7}));
}

TEST(parser_stray_eox) {
  Recorder r;
  r.feed({0xF7});
  CHECK_EQ(r.got.size(), 0);
  CHECK_EQ(r.parser.stats().invalid_status_bytes, 1);
}

TEST(parser_system_common) {
  Recorder r;
  r.feed({0xF6, 0xF1, 0x23, 0xF2, 0x10, 0x02, 0xF3, 0x07});
  CHECK_EQ(r.got.size(), 4);
  CHECK(is_msg(r.got[0].msg, 0xF6));
  CHECK(is_msg(r.got[1].msg, 0xF1, 0x23));
  CHECK(is_msg(r.got[2].msg, 0xF2, 0x10, 0x02));
  CHECK_EQ(r.got[2].msg.song_position(), 0x10 | (0x02 << 7));
  CHECK(is_msg(r.got[3].msg, 0xF3, 0x07));
}

TEST(parser_system_common_cancels_running_status) {
  Recorder r;
  r.feed({0x90, 60, 100, 0xF6, 62, 100});
  CHECK_EQ(r.got.size(), 2);
  CHECK_EQ(r.parser.stats().stray_data_bytes, 2);
  // System common data bytes do not start running status either
  r.got.clear();
  r.feed({0xF3, 1, 2});
  CHECK_EQ(r.got.size(), 1);
  CHECK_EQ(r.parser.stats().stray_data_bytes, 3);
}

TEST(parser_realtime_keeps_running_status) {
  Recorder r;
  r.feed({0x90, 60, 100, 0xF8, 62, 100});
  CHECK_EQ(r.got.size(), 3);
  CHECK(is_msg(r.got[2].msg, 0x90, 62, 100));
}

TEST(parser_status_interrupts_partial_message) {
  Recorder r;
  r.feed({0x90, 60, 0xB0, 7, 99});
  CHECK_EQ(r.got.size(), 1);
  CHECK(is_msg(r.got[0].msg, 0xB0, 7, 99));
}

TEST(parser_sysex_truncation) {
  Recorder r(6);
  r.feed({0xF0, 1, 2, 3, 4, 5, 6, 7, 0xF7});
  CHECK_EQ(r.got.size(), 1);
  CHECK(r.got[0].msg.sysex_truncated);
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 1, 2, 3, 4, 0xF7}));
  CHECK_EQ(r.parser.stats().sysex_truncated, 1);

  // Exactly fits: not truncated
  r.got.clear();
  r.feed({0xF0, 1, 2, 3, 4, 0xF7});
  CHECK_EQ(r.got.size(), 1);
  CHECK(!r.got[0].msg.sysex_truncated);
  CHECK_EQ(r.got[0].msg.sysex_length, 6);
  CHECK_EQ(r.parser.stats().sysex_truncated, 1);

  // A long message then a short one: the flag does not stick
  r.got.clear();
  r.feed({0xF0, 1, 2, 3, 4, 5, 6, 0xF7, 0xF0, 9, 0xF7});
  CHECK_EQ(r.got.size(), 2);
  CHECK(r.got[0].msg.sysex_truncated);
  CHECK(!r.got[1].msg.sysex_truncated);
}

TEST(parser_sysex_minimum_buffer) {
  Recorder r(2);
  r.feed({0xF0, 1, 2, 0xF7});
  CHECK_EQ(r.got.size(), 1);
  CHECK((r.got[0].sysex == std::vector<uint8_t>{0xF0, 0xF7}));
  CHECK(r.got[0].msg.sysex_truncated);
}

TEST(parser_sysex_without_buffer) {
  Recorder r(0);
  r.feed({0xF0, 1, 2, 0xF7, 0x90, 1, 2});
  CHECK_EQ(r.got.size(), 1);
  CHECK(is_msg(r.got[0].msg, 0x90, 1, 2));
  CHECK_EQ(r.parser.stats().sysex_truncated, 1);
}

TEST(parser_long_sysex_never_overflows) {
  std::vector<uint8_t> storage(16 + 8, 0xAA);
  Recorder r(0);
  r.parser.set_sysex_buffer(storage.data(), 16);
  r.parser.feed(0xF0);
  for (int i = 0; i < 1000; i++)
    r.parser.feed(static_cast<uint8_t>(i & 0x7F));
  r.parser.feed(0xF7);
  CHECK_EQ(r.got.size(), 1);
  CHECK_EQ(r.got[0].msg.sysex_length, 16);
  for (size_t i = 16; i < storage.size(); i++)
    CHECK_EQ(storage[i], 0xAA);
}

TEST(parser_reset) {
  Recorder r;
  r.feed({0x90, 60});
  r.parser.reset();
  r.feed({100});
  CHECK_EQ(r.got.size(), 0);
  r.feed({0xF0, 1});
  CHECK(r.parser.in_sysex());
  r.parser.reset();
  CHECK(!r.parser.in_sysex());
  r.feed({0xF7});
  CHECK_EQ(r.got.size(), 0);
}

TEST(parser_feed_buffer) {
  Recorder r;
  const uint8_t bytes[] = {0x90, 1, 2, 3, 4};
  r.parser.feed(bytes, sizeof(bytes));
  CHECK_EQ(r.got.size(), 2);
}

// ---------------- MidiEncoder ----------------

TEST(encoder_rejects_invalid_and_small_buffers) {
  uint8_t out[8];
  CHECK_EQ(MidiEncoder::encode(MidiMessage{}, out, sizeof(out)), 0);
  CHECK_EQ(MidiEncoder::encode(MidiMessage::note_on(1, 2, 3), out, 2), 0);
  CHECK_EQ(MidiEncoder::encode(MidiMessage::note_on(1, 2, 3), nullptr, 3), 0);
  const uint8_t sx[] = {0xF0, 1, 2, 3, 4, 5, 6, 7, 8, 0xF7};
  CHECK_EQ(MidiEncoder::encode(MidiMessage::sysex(sx, sizeof(sx)), out, sizeof(out)), 0);
  MidiMessage eox;
  eox.status = 0xF7;
  CHECK_EQ(MidiEncoder::encode(eox, out, sizeof(out)), 0);
  MidiMessage undef;
  undef.status = 0xF4;
  CHECK_EQ(MidiEncoder::encode(undef, out, sizeof(out)), 0);
}

TEST(encoder_round_trip_every_type) {
  const uint8_t sx[] = {0xF0, 0x43, 0x10, 0x4C, 0x00, 0xF7};
  const MidiMessage msgs[] = {
      MidiMessage::note_off(1, 60, 64),
      MidiMessage::note_on(2, 61, 100),
      MidiMessage::poly_pressure(3, 62, 10),
      MidiMessage::control_change(4, 7, 127),
      MidiMessage::program_change(5, 99),
      MidiMessage::channel_pressure(6, 50),
      MidiMessage::pitch_bend(7, -1234),
      MidiMessage::sysex(sx, sizeof(sx)),
      MidiMessage::time_code_quarter_frame(0x71),
      MidiMessage::song_position(4321),
      MidiMessage::song_select(12),
      MidiMessage::tune_request(),
      MidiMessage::realtime(MidiType::Clock),
      MidiMessage::realtime(MidiType::Start),
      MidiMessage::realtime(MidiType::Continue),
      MidiMessage::realtime(MidiType::Stop),
      MidiMessage::realtime(MidiType::ActiveSensing),
      MidiMessage::realtime(MidiType::SystemReset),
  };
  for (const auto &m : msgs) {
    uint8_t out[16];
    const size_t len = MidiEncoder::encode(m, out, sizeof(out));
    CHECK(len > 0);
    CHECK_EQ(len, MidiEncoder::encoded_length(m));
    Recorder r;
    r.parser.feed(out, len);
    CHECK_EQ(r.got.size(), 1);
    if (r.got.size() != 1)
      continue;
    CHECK(is_msg(r.got[0].msg, m.status, m.data1, m.data2));
    if (m.is_sysex()) {
      CHECK((r.got[0].sysex == std::vector<uint8_t>(sx, sx + sizeof(sx))));
    }
  }
}

TEST(stream_encoder_running_status_off_by_default) {
  MidiStreamEncoder enc;
  uint8_t out[3];
  CHECK_EQ(enc.encode(MidiMessage::note_on(1, 60, 100), out, 3), 3);
  CHECK_EQ(enc.encode(MidiMessage::note_on(1, 61, 100), out, 3), 3);
  CHECK_EQ(out[0], 0x90);
}

TEST(stream_encoder_running_status) {
  MidiStreamEncoder enc;
  enc.set_running_status(true);
  std::vector<uint8_t> stream;
  auto put = [&](const MidiMessage &m) {
    uint8_t out[16];
    const size_t len = enc.encode(m, out, sizeof(out));
    stream.insert(stream.end(), out, out + len);
    return len;
  };
  CHECK_EQ(put(MidiMessage::note_on(1, 60, 100)), 3);
  CHECK_EQ(put(MidiMessage::note_on(1, 62, 100)), 2);           // running status
  CHECK_EQ(put(MidiMessage::realtime(MidiType::Clock)), 1);      // real-time: untouched
  CHECK_EQ(put(MidiMessage::note_on(1, 64, 100)), 2);           // still running
  CHECK_EQ(put(MidiMessage::note_on(2, 64, 100)), 3);           // new status
  CHECK_EQ(put(MidiMessage::program_change(2, 1)), 2);           // new status
  CHECK_EQ(put(MidiMessage::program_change(2, 2)), 1);           // running
  CHECK_EQ(put(MidiMessage::tune_request()), 1);                 // system common clears
  CHECK_EQ(put(MidiMessage::program_change(2, 3)), 2);           // status again
  const uint8_t sx[] = {0xF0, 0x01, 0xF7};
  CHECK_EQ(put(MidiMessage::sysex(sx, sizeof(sx))), 3);          // SysEx clears
  CHECK_EQ(put(MidiMessage::program_change(2, 4)), 2);           // status again

  // The stream decodes back to the same messages
  Recorder r;
  r.parser.feed(stream.data(), stream.size());
  CHECK_EQ(r.got.size(), 11);
  CHECK_EQ(r.parser.stats().errors(), 0);
  if (r.got.size() == 11) {
    CHECK(is_msg(r.got[1].msg, 0x90, 62, 100));
    CHECK(is_msg(r.got[2].msg, 0xF8));
    CHECK(is_msg(r.got[3].msg, 0x90, 64, 100));
    CHECK(is_msg(r.got[6].msg, 0xC1, 2));
    CHECK(is_msg(r.got[10].msg, 0xC1, 4));
  }

  enc.reset();
  CHECK_EQ(put(MidiMessage::program_change(2, 5)), 2);
}

TEST(stream_encoder_note_sent) {
  MidiStreamEncoder enc;
  enc.set_running_status(true);
  uint8_t out[3];
  enc.encode(MidiMessage::note_on(1, 60, 100), out, 3);
  const uint8_t sx[] = {0xF0, 0xF7};
  enc.note_sent(MidiMessage::sysex(sx, 2));
  CHECK_EQ(enc.encode(MidiMessage::note_on(1, 60, 100), out, 3), 3);
  enc.note_sent(MidiMessage::realtime(MidiType::Clock));
  CHECK_EQ(enc.encode(MidiMessage::note_on(1, 60, 100), out, 3), 2);
}

TEST(stream_encoder_failed_write_keeps_state) {
  MidiStreamEncoder enc;
  enc.set_running_status(true);
  uint8_t out[3];
  CHECK_EQ(enc.encode(MidiMessage::note_on(1, 60, 100), out, 2), 0);
  CHECK_EQ(enc.encode(MidiMessage::note_on(1, 60, 100), out, 3), 3);
}
