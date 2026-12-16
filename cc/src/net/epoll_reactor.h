#ifndef TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_
#define TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_

#include "net/io_context.h"
#include "net/unique_fd.h"
#include "result/result.h"
#include <expected>
#include <system_error>

namespace torrential {
namespace net {

class EpollReactor {
 public:

  static torrential::result::Result<EpollReactor> Create();

  void Wake();

  void RegisterRead(int fd, IoContext::Handler);

  void RegisterWrite(int fd, IoContext::Handler);

  void Remove(int fd);

  void Cancel(int fd);

  void Wait(int timeout_ms);

  bool HasPending() const;

 private:
  EpollReactor(UniqueFd&& wakeup_fd, UniqueFd&& epoll_fd);

  UniqueFd wakeup_fd_;
  UniqueFd epoll_fd_;
};

}  // namespace net
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_NET_EPOLL_REACTOR_H_
