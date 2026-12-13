#include "net/epoll_reactor.h"

#include <cerrno>
#include <expected>
#include <system_error>
#include <utility>

#include <sys/eventfd.h>
#include <sys/epoll.h>

namespace torrential {
namespace net {

EpollReactor::EpollReactor(UniqueFd&& wakeup_fd, UniqueFd&& epoll_fd)
  : wakeup_fd_(std::move(wakeup_fd)), epoll_fd_(std::move(epoll_fd)) {

}

std::expected<EpollReactor, std::error_code> EpollReactor::Create() {
  UniqueFd wakeup_fd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
  if (!wakeup_fd) {
    return std::unexpected(std::error_code(errno, std::generic_category()));
  }
  UniqueFd epoll_fd(::epoll_create1(EPOLL_CLOEXEC));
  if (!epoll_fd) {
    return std::unexpected(std::error_code(errno, std::generic_category()));
  }
  ::epoll_event ev{};
  ev.events = EPOLLIN;
  ev.data.fd = wakeup_fd.Get();

  if (::epoll_ctl(epoll_fd.Get(), EPOLL_CTL_ADD, wakeup_fd.Get(), &ev) == -1) {
    int err = errno;
    errno = 0;
    return std::unexpected(std::error_code(err, std::generic_category()));
  }
  return EpollReactor(std::move(wakeup_fd), std::move(epoll_fd));
}


}  // namespace net
}  // namespace torrential
