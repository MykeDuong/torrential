#ifndef TORRENTIAL_CC_SRC_NET_IO_CONTEXT_H_
#define TORRENTIAL_CC_SRC_NET_IO_CONTEXT_H_


#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>

namespace torrential {
namespace net {

// IoContext helps us schedule and handle asynchronous works.
class IoContext {
 public:
  using Handler = std::move_only_function<void()>;

  // WorkGuard represents ongoing works and guards againsts Run() being returned.
  class WorkGuard { public:
    explicit WorkGuard(IoContext&);

    // WorkGuard is non-copyable: avoid incrementing outstanding work.
    WorkGuard(const WorkGuard&) = delete;
    WorkGuard& operator=(const WorkGuard&) = delete;

    // Explicit moves for Reset() & context exchange.
    WorkGuard(WorkGuard&&) noexcept;
    WorkGuard& operator=(WorkGuard&&) noexcept;

    // Explicit Destructor for Reset() and null context handling.
    ~WorkGuard();

    // Idempotent Reset: If there is real context ptr, set it to null
    // and decrement the context's outstanding work.
    void Reset();
   private:
    IoContext* context_ = nullptr;
  };

  IoContext() = default;
  ~IoContext() = default;

  // Non-movable, non-copyable
  IoContext(const IoContext&) = delete;
  IoContext& operator=(const IoContext&) = delete;
  IoContext(IoContext&&) = delete;
  IoContext& operator=(IoContext&&) = delete;

  // Post a handler into the queue.
  void Post(Handler);

  // Perform the handlers until there is no outstanding work left.
  std::size_t Run();

  // Perform the current handlers non-blocking.
  std::size_t Poll();

  // Stop Running workers and return.
  void Stop();

  // Check the stop state of the IoContext.
  bool Stopped() const;

  // Resume (allow Run()) to perform handlers.
  void Restart();

  // Get the number of outstanding works.
  std::size_t GetOutstandingWorkCount() const;

  // Get the number of handler in the ready queue.
  std::size_t GetReadyHandlerCount() const;
 private:
  std::deque<Handler> handlers_;
  mutable std::mutex mutex_;
  std::condition_variable cv_;
  bool stopped_ = false;
  std::size_t outstanding_work_ = 0;
};

}  // namespace net
}  // namespace torrential

#endif  /* TORRENTIAL_CC_SRC_NET_IO_CONTEXT_H_ */
