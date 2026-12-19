#ifndef TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_
#define TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_

#include <unordered_map>
#include <vector>

#include "net/handler.h"
#include "net/unique_fd.h"
#include "result/result.h"

namespace torrential {
namespace net {

struct ReadyEvent {
  WaitHandler handler = nullptr;
  result::Status status = {};

  void operator()() { if (handler) handler(status); }
};

// Epoll Reactor handles epoll operations and reactions.
// It is NOT thread-safe, except for Wake(). EpollReactor operations
// should be handled in an event loop.
class EpollReactor {
 public:
  static constexpr int kMaxEventsPerWait = 64;

  // Non-copyable
  EpollReactor(const EpollReactor&) = delete;
  EpollReactor& operator=(const EpollReactor&) = delete;

  // Movable
  EpollReactor(EpollReactor&&) noexcept;
  EpollReactor& operator=(EpollReactor&&) noexcept;

  ~EpollReactor();

  [[nodiscard]] static result::Result<EpollReactor> Create();

  // Wake is NOT safe concurrently with move/destruction
  void Wake() const;

  // RegisterRead/Write
  // In case of invalid modification when the fd is already registered
  // but now invalid or else, fd and registered handler will NOT be dropped.
  // Users are encouraged to call Remove(fd) after this event.
  //
  // EBUSY will be returned if another handler is already registered.
  [[nodiscard]] result::Status RegisterRead(int fd, WaitHandler);

  [[nodiscard]] result::Status RegisterWrite(int fd, WaitHandler);

  // Please call Remove(fd) before closing fd
  void Remove(int fd);

  // Will remove the fd if the modification fails with fd issues. This is
  // potentially due to the user accidentally release the fd without calling
  // Remove(fd).
  //
  // Can return empty vector if either (1) timeout_ms waited, (2) Wake()
  // called or (3) EINTR received.
  //
  // ReadyEvent can have errors when EPOLL_CTL_MOD fails.
  // 
  // timeout_ms < 0 blocks indefinitely
  //
  // EPOLLERR / EPOLLHUP currently returns ok status. EAGAIN will returns empty
  // array for callers to call again.
  [[nodiscard]] result::Result<std::vector<ReadyEvent>> Wait(int timeout_ms);

  [[nodiscard]] bool HasPending() const;

 private:
  struct FdState {
    WaitHandler read_handler;
    WaitHandler write_handler;
  };
  enum class EpollDirection { kRead, kWrite };

  EpollReactor(UniqueFd wakeup_fd, UniqueFd epoll_fd);

  // Register a handler for a fd with a particular direction
  // (read - EPOLLIN, write - EPOLLOUT)
  //
  // In case of invalid modification when the fd is already registered
  // but now invalid or else, fd and registered handler will NOT be dropped.
  // Users are encouraged to call Remove(fd) after this event.
  // This guaranteed behavior is to avoid re-registration of fd in a retry
  // loop giving different results.
  result::Status RegisterHandler(int fd, WaitHandler, EpollDirection);

  void ErasePending(std::unordered_map<int, FdState>::iterator);

  // Flush all pending fds safely. Assumes that epoll_fd_ is closed
  // to not delete fds manually.
  void FlushPending();

  UniqueFd wakeup_fd_;
  UniqueFd epoll_fd_;
  std::unordered_map<int, FdState> pending_;
};

}  // namespace net
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_
