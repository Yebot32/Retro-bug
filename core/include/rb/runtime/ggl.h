/*
 * RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
 *
 * rb::runtime::Ggl — the Global Guest Lock (M2).
 *
 * One per guest process (the `AbiContext` owns it; `GuestProcess::ggl()` reaches it). At most one host
 * thread executes guest code at a time. The lock is released around blocking syscalls and host slots
 * that permit it. At each preemption slice (`AbiContext::kSliceSteps`), ownership passes to the
 * earliest waiter if the queue is occupied. The lock makes the shared executors (one Tier J, one Tier I
 * per process — they are stateless between `Run` calls), the kuser helpers' read-then-write and the monitor's
 * process tables safe without each having its own lock.
 *
 * **Fair, by construction.** A plain `std::mutex` lets the releasing thread barge straight back in (release,
 * yield, re-acquire can win every time), so a guest thread spinning without syscalls would starve every other
 * one — the failure slicing exists to prevent. A FIFO queue gives each handoff to the longest waiter.
 *
 * Lock order (the only rule): the GGL is never *waited for* while holding any other engine lock that a GGL
 * holder may also wait for. Everything the GGL protects is touched only by its holder; host code that runs
 * with it released (host slots, a blocking syscall's wait) must not touch guest-process tables without
 * re-acquiring it (`Held`), and must not hold a host lock across that re-acquire that a GGL holder takes.
 */
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace rb::runtime {

class Ggl {
 public:
  Ggl() = default;
  Ggl(const Ggl&) = delete;
  Ggl& operator=(const Ggl&) = delete;

  // An OpenSL callback needs a turn before the device runs out of samples.
  // Keep the FIFO order, but ask current owners to yield sooner while it waits.
  class AudioCallback {
   public:
    explicit AudioCallback(Ggl& g) : prior_(audio_lock_) { audio_lock_ = &g; }
    ~AudioCallback() { audio_lock_ = prior_; }
    AudioCallback(const AudioCallback&) = delete;
    AudioCallback& operator=(const AudioCallback&) = delete;

   private:
    Ggl* prior_;
  };

  [[nodiscard]] bool audio_contended() const {
    return audio_contended_.load(std::memory_order_relaxed);
  }

  [[nodiscard]] bool audio_waiting() const {
    return audio_waiters_.load(std::memory_order_relaxed) != 0;
  }

  /// Waits for this thread's turn (FIFO) and takes the lock. Not recursive: a thread that already holds it
  /// gets nothing new — the call is counted in `misuses()` and returns — because a second hold could only be
  /// released by a second `Release`, and the RAII helpers below are the supported way in.
  void Acquire() {
    if (HeldByMe()) {
      misuses_.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    std::unique_lock<std::mutex> lk(mu_);
    if (first_ != nullptr || owner_.load(std::memory_order_relaxed) != std::thread::id{}) Wait(lk);
    owner_.store(std::this_thread::get_id(), std::memory_order_release);
    acquisitions_.fetch_add(1, std::memory_order_relaxed);
  }

  /// Hands the lock to the first waiter. A thread that does not hold it changes nothing (counted in
  /// `misuses()`), so a stray release cannot let two threads into guest code.
  void Release() {
    if (!HeldByMe()) {
      misuses_.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    std::lock_guard<std::mutex> lk(mu_);
    Unlock();
  }

  /// At a guest slice boundary, join the end of the queue if any thread is waiting.
  /// Returns with ownership, keeping it throughout when the queue is empty.
  bool HandoffIfWaiting() {
    if (!HeldByMe()) {
      misuses_.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    std::unique_lock<std::mutex> lk(mu_);
    if (first_ == nullptr) return false;
    Unlock();
    Wait(lk);
    owner_.store(std::this_thread::get_id(), std::memory_order_release);
    acquisitions_.fetch_add(1, std::memory_order_relaxed);
    return true;
  }

  [[nodiscard]] bool HeldByMe() const {
    return owner_.load(std::memory_order_acquire) == std::this_thread::get_id();
  }

  /// How many host threads are waiting for the lock right now (0 or more). Advisory: it can change the
  /// moment it is read.
  [[nodiscard]] std::uint64_t waiters() const {
    std::lock_guard<std::mutex> lk(mu_);
    return waiters_;
  }
  [[nodiscard]] std::uint64_t acquisitions() const { return acquisitions_.load(std::memory_order_relaxed); }
  [[nodiscard]] std::uint64_t misuses() const { return misuses_.load(std::memory_order_relaxed); }

  /// Holds the GGL for a scope; a no-op when this thread already holds it (a nested guest call made from
  /// code that runs under the lock).
  class Held {
   public:
    explicit Held(Ggl& g) : g_{g}, took_{!g.HeldByMe()} {
      if (took_) g_.Acquire();
    }
    ~Held() {
      if (took_) g_.Release();
    }
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;

   private:
    Ggl& g_;
    bool took_;
  };

  /// Releases the GGL for a scope and re-acquires it on exit, such as during a host call or blocking
  /// syscall. A no-op when this thread does not hold it.
  class Released {
   public:
    explicit Released(Ggl& g) : g_{g}, was_{g.HeldByMe()} {
      if (was_) g_.Release();
    }
    ~Released() {
      if (was_) g_.Acquire();
    }
    Released(const Released&) = delete;
    Released& operator=(const Released&) = delete;

   private:
    Ggl& g_;
    bool was_;
  };

 private:
  struct Waiter {
    std::condition_variable ready;
    Waiter* next = nullptr;
  };

  // Called with mu_ held so the first waiter stays linked throughout notification.
  void Unlock() {
    owner_.store(std::thread::id{}, std::memory_order_release);
    if (first_ != nullptr) first_->ready.notify_one();
  }

  void Wait(std::unique_lock<std::mutex>& lk) {
    // The waiter owns this node until it takes the lock and unlinks itself.
    // Release notifies under mu_ so the node cannot disappear during the wakeup.
    Waiter self;
    if (last_ != nullptr) last_->next = &self;
    else first_ = &self;
    last_ = &self;
    ++waiters_;
    const bool audio = audio_lock_ == this;
    if (audio) {
      audio_contended_.store(true, std::memory_order_relaxed);
      audio_waiters_.fetch_add(1, std::memory_order_relaxed);
    }
    self.ready.wait(lk, [&] {
      return first_ == &self && owner_.load(std::memory_order_relaxed) == std::thread::id{};
    });
    first_ = self.next;
    if (first_ == nullptr) last_ = nullptr;
    if (audio) audio_waiters_.fetch_sub(1, std::memory_order_relaxed);
    --waiters_;
  }

  inline static thread_local Ggl* audio_lock_ = nullptr;
  std::atomic<bool> audio_contended_{false};
  std::atomic<unsigned> audio_waiters_{0};
  mutable std::mutex mu_;
  Waiter* first_ = nullptr;
  Waiter* last_ = nullptr;
  std::uint64_t waiters_ = 0;
  std::atomic<std::thread::id> owner_{};
  std::atomic<std::uint64_t> acquisitions_{0};
  std::atomic<std::uint64_t> misuses_{0};
};

}  // namespace rb::runtime
