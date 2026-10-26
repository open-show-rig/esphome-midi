#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "esphome/core/lock_free_queue.h"

namespace esphome::midi {

/// Queue of received MIDI bytes from another task (BLE, TinyUSB, a socket task) to the main loop.
///
/// Single producer, single consumer. The producer (the other task) calls push(); the main loop calls drain()
/// and feeds the bytes into the port with receive_bytes_(), so triggers always fire on the main loop.
///
/// All storage is inside the object: push() never allocates. When the queue is full, bytes are dropped and
/// counted; the receive parser recovers at the next status byte.
///
/// Usage in a transport:
///   MidiRxQueue<16, 32> rx_queue_;
///   // other task:   this->rx_queue_.push(data, len);
///   // loop():       this->rx_queue_.drain([this](const uint8_t *d, size_t n) { this->receive_bytes_(d, n); });
///
/// @tparam SLOTS number of chunks (1-254)
/// @tparam CHUNK bytes per chunk (1-255)
template<uint8_t SLOTS, uint8_t CHUNK = 32> class MidiRxQueue {
  static_assert(SLOTS >= 1 && SLOTS <= 254, "MidiRxQueue SLOTS must be 1-254");
  static_assert(CHUNK >= 1, "MidiRxQueue CHUNK must be at least 1");

 public:
  MidiRxQueue() {
    for (auto &chunk : this->chunks_)
      this->free_.push(&chunk);
  }
  MidiRxQueue(const MidiRxQueue &) = delete;
  MidiRxQueue &operator=(const MidiRxQueue &) = delete;

  /// Producer side. Returns false if some bytes were dropped because the queue is full.
  bool push(const uint8_t *data, size_t length) {
    while (length > 0) {
      Chunk *chunk = this->free_.pop();
      if (chunk == nullptr) {
        this->filled_.increment_dropped_count();
        return false;
      }
      const size_t n = length < CHUNK ? length : CHUNK;
      std::memcpy(chunk->data, data, n);
      chunk->length = static_cast<uint8_t>(n);
      // Cannot fail: there are as many slots in filled_ as chunks.
      this->filled_.push(chunk);
      data += n;
      length -= n;
    }
    return true;
  }

  /// Consumer side (main loop). Calls fn(const uint8_t *data, size_t length) for each queued chunk, oldest
  /// first. Returns the number of chunks handled.
  template<typename F> size_t drain(F &&fn) {
    size_t count = 0;
    Chunk *chunk;
    while ((chunk = this->filled_.pop()) != nullptr) {
      fn(static_cast<const uint8_t *>(chunk->data), static_cast<size_t>(chunk->length));
      this->free_.push(chunk);
      count++;
    }
    return count;
  }

  /// Consumer side: number of times push() dropped bytes since the last call.
  uint16_t get_and_reset_overflow_count() { return this->filled_.get_and_reset_dropped_count(); }

  bool empty() const { return this->filled_.empty(); }

 protected:
  struct Chunk {
    uint8_t length;
    uint8_t data[CHUNK];
  };

  Chunk chunks_[SLOTS]{};
  // Both rings hold every chunk at once, plus the slot a ring buffer keeps empty.
  LockFreeQueue<Chunk, static_cast<uint8_t>(SLOTS + 1)> free_;    // consumer pushes, producer pops
  LockFreeQueue<Chunk, static_cast<uint8_t>(SLOTS + 1)> filled_;  // producer pushes, consumer pops
};

}  // namespace esphome::midi
