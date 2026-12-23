// Escher desktop: a ring of samples between exactly one writer and one reader
// thread, without locks, so that the sound card's thread never waits.
#ifndef ESCHER_DESKTOP_RING_H_
#define ESCHER_DESKTOP_RING_H_
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

class Ring {
 public:
  explicit Ring(size_t size) : buf_(size) {}
  size_t Size() const {
    return w_.load(std::memory_order_acquire) -
           r_.load(std::memory_order_acquire);
  }
  // Returns how many were taken; the rest do not fit.
  size_t Push(const float* p, size_t n) {
    size_t w = w_.load(std::memory_order_relaxed),
           r = r_.load(std::memory_order_acquire);
    n = std::min(n, buf_.size() - (w - r));
    for (size_t i = 0; i < n; i++) buf_[(w + i) % buf_.size()] = p[i];
    w_.store(w + n, std::memory_order_release);
    return n;
  }
  size_t Pop(float* p, size_t n) {
    size_t r = r_.load(std::memory_order_relaxed),
           w = w_.load(std::memory_order_acquire);
    n = std::min(n, w - r);
    for (size_t i = 0; i < n; i++) p[i] = buf_[(r + i) % buf_.size()];
    r_.store(r + n, std::memory_order_release);
    return n;
  }
  // Only while neither side is running.
  void Clear() {
    r_.store(0);
    w_.store(0);
  }

 private:
  std::vector<float> buf_;
  std::atomic<size_t> r_{0}, w_{0};
};

#endif  // ESCHER_DESKTOP_RING_H_
