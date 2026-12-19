#ifndef TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_
#define TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_

#include <unordered_map>
#include <vector>

#include "net/handler.h"
#include "net/unique_fd.h"
#include "result/result.h"

namespace torrential {
namespace net {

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
  EpollReactor(EpollReactor&&) noexcept = default;
  EpollReactor& operator=(EpollReactor&&) noexcept;

  ~EpollReactor();

  [[nodiscard]] static result::Result<EpollReactor> Create();

  void Wake() const;

  [[nodiscard]] result::Status RegisterRead(int fd, Handler);

  [[nodiscard]] result::Status RegisterWrite(int fd, Handler);

  // Please call Remove(fd) before closing fd
  void Remove(int fd);

  // Will remove the fd if the modification fails with fd issues. This is
  // potentially due to the user accidentally release the fd without calling
  // Remove(fd).
  //
  // Can return empty vector if either (1) timeout_ms waited, (2) Wake()
  // called or (3) EINTR received.
  [[nodiscard]] result::Result<std::vector<Handler>> Wait(int timeout_ms);

  [[nodiscard]] bool HasPending() const;

 private:
  struct FdState {
    Handler read_handler;
    Handler write_handler;
  };
  enum class EpollDirection { kRead, kWrite };

  UniqueFd wakeup_fd_;
  UniqueFd epoll_fd_;
  std::unordered_map<int, FdState> pending_;

  EpollReactor(UniqueFd wakeup_fd, UniqueFd epoll_fd);

  // Register a handler for a fd with a particular direction
  // (read - EPOLLIN, write - EPOLLOUT)
  result::Status RegisterHandler(int fd, Handler, EpollDirection);

  void ErasePending(std::unordered_map<int, FdState>::iterator);

  // Flush all pending fds safely. Assumes that epoll_fd_ is closed
  // to not delete fds manually.
  void FlushPending();
};

}  // namespace net
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_
