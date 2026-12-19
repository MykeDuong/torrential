#include "net/epoll_reactor.h"

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/types.h>
#include <unistd.h>

#include <array>
#include <cstddef>
#include <cerrno>
#include <cstdint>
#include <system_error>
#include <utility>
#include <vector>

#include "result/error.h"
#include "result/macros.h"
#include "result/result.h"

namespace torrential {
namespace net {

using result::Result;
using result::Status;
using result::OkStatus;
using result::CreateErrnoError;
using result::CreateError;

namespace {

constexpr uint32_t kErrorOrHangUpMask = EPOLLERR | EPOLLHUP;

// The syscall should be called directly in the argument
// for errno
Result<UniqueFd> CreateUniqueFdFromSyscall(int syscall_fd) {
  if (syscall_fd < 0) {
    return CreateErrnoError();
  }
  return UniqueFd(syscall_fd);
}

}  // namespace

EpollReactor::EpollReactor(UniqueFd wakeup_fd, UniqueFd epoll_fd)
  : wakeup_fd_(std::move(wakeup_fd)), epoll_fd_(std::move(epoll_fd)) {
}

EpollReactor& EpollReactor::operator=(EpollReactor&& that) noexcept {
  if (this == &that) {
    return *this;
  }

  epoll_fd_.Reset();
  wakeup_fd_.Reset();
  FlushPending();

  epoll_fd_ = std::move(that.epoll_fd_);
  wakeup_fd_ = std::move(that.wakeup_fd_);
  pending_ = std::exchange(that.pending_, {});
  return *this;
}

EpollReactor::~EpollReactor() {
  epoll_fd_.Reset();
  wakeup_fd_.Reset();
  FlushPending();
}

void EpollReactor::FlushPending() {
  // destroys pending_ to avoid handlers touching reactor
  // loop to avoid handlers adding some other fds/handlers back.
  while (!pending_.empty()) {
    // avoid handlers destruction in pending_ touching pending_
    auto old_pending = std::exchange(pending_, {});
  }
}

Result<EpollReactor> EpollReactor::Create() {
  TORRENTIAL_ASSIGN_OR_RETURN(
      UniqueFd wakeup_fd,
      CreateUniqueFdFromSyscall(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)));

  TORRENTIAL_ASSIGN_OR_RETURN(
      UniqueFd epoll_fd,
      CreateUniqueFdFromSyscall(::epoll_create1(EPOLL_CLOEXEC)));

  ::epoll_event ev{};
  ev.events = EPOLLIN;
  ev.data.fd = wakeup_fd.Get();

  if (::epoll_ctl(epoll_fd.Get(), EPOLL_CTL_ADD, wakeup_fd.Get(), &ev) == -1) {
    return CreateErrnoError();
  }
  return EpollReactor(std::move(wakeup_fd), std::move(epoll_fd));
}

void EpollReactor::Wake() const {
  if (!wakeup_fd_) { return; }
  const uint64_t event_val{1};
  ssize_t n;
  do {
    n = ::write(wakeup_fd_.Get(), &event_val, sizeof(event_val));
  } while (n == -1 && errno == EINTR);
}

Status EpollReactor::RegisterRead(int fd, Handler handler) {
  return RegisterHandler(fd, std::move(handler), EpollDirection::kRead);
}

Status EpollReactor::RegisterWrite(int fd, Handler handler) {
  return RegisterHandler(fd, std::move(handler), EpollDirection::kWrite);
}

Status EpollReactor::RegisterHandler(int fd, Handler handler,
                                     EpollDirection direction) {
  if (!handler) {
    return CreateError(std::errc::invalid_argument);
  }
  const uint32_t action =
      direction == EpollDirection::kRead ? EPOLLIN : EPOLLOUT;

  auto it = pending_.find(fd);
  if (it == pending_.end()) {
    ::epoll_event ev{};
    ev.events = action;
    ev.data.fd = fd;
    if (::epoll_ctl(epoll_fd_.Get(), EPOLL_CTL_ADD, fd, &ev) == -1) {
      return CreateErrnoError();
    }
    FdState state;
    if (direction == EpollDirection::kRead) {
      state.read_handler = std::move(handler);
    } else {
      state.write_handler = std::move(handler);
    }

    pending_.try_emplace(fd, std::move(state));
    return OkStatus();
  }
  if ((action == EPOLLIN && it->second.read_handler) ||
      (action == EPOLLOUT && it->second.write_handler)) {
    return CreateError(std::errc::device_or_resource_busy);  // EBUSY
  }
  // fd exist before, it should already wait
  ::epoll_event ev{};
  ev.events = EPOLLIN | EPOLLOUT;
  ev.data.fd = fd;
  if (::epoll_ctl(epoll_fd_.Get(), EPOLL_CTL_MOD, fd, &ev) == -1) {
    int err = errno;
    if (err == EBADF || err == ENOENT || err == EPERM) {
      ErasePending(it);
    }
    return CreateErrnoError(err);
  }
  if (direction == EpollDirection::kRead) {
    it->second.read_handler = std::move(handler);
  } else {
    it->second.write_handler = std::move(handler);
  }
  return OkStatus();
}

void EpollReactor::Remove(int fd) {
  const auto it = pending_.find(fd);
  if (it == pending_.end()) {
    return;
  }
  ::epoll_ctl(epoll_fd_.Get(), EPOLL_CTL_DEL, fd, nullptr);
  // Get it out to avoid pending_ access during .erase()
  ErasePending(it);
}

Result<std::vector<Handler>> EpollReactor::Wait(int timeout_ms) {
  std::array<::epoll_event, kMaxEventsPerWait> events;

  int epoll_result = ::epoll_wait(epoll_fd_.Get(), events.data(),
                                  kMaxEventsPerWait, timeout_ms);
  if (epoll_result == -1) {
    if (errno == EINTR) {
      return {};
    }
    return CreateErrnoError();
  }
  if (epoll_result == 0) {  // Expired after timeout
    return {};
  }

  std::vector<Handler> ready_handlers;
  std::vector<FdState> dropped;
  // small optimization to lazy reserve only when it's not just a wakeup.
  // Avoid heap allocation in a wakeup-only call.
  bool reserve_ready_handlers = false;
  for (int i = 0; i < epoll_result; i++) {
    ::epoll_event& event = events[i];
    int fd = event.data.fd;
    if (fd == wakeup_fd_.Get()) {  // wake up call
      // Drain wakeup fd
      ssize_t wakeup_read_res = -1;
      do {
        uint64_t buf;
        wakeup_read_res = ::read(wakeup_fd_.Get(), &buf, sizeof(buf));
      } while (wakeup_read_res == -1 && errno == EINTR);
      continue;
    }

    auto it = pending_.find(fd);
    if (it == pending_.end()) {
      continue;
    }

    bool handlers_extracted = false;
    if (!reserve_ready_handlers) {
      ready_handlers.reserve(static_cast<std::size_t>(epoll_result) * 2);
      reserve_ready_handlers = true;
    }

    if (it->second.read_handler
        && (event.events & (EPOLLIN | kErrorOrHangUpMask)) != 0) {
      ready_handlers.emplace_back(
          std::exchange(it->second.read_handler, nullptr));
      handlers_extracted = true;
    }

    if (it->second.write_handler
        && (event.events & (EPOLLOUT | kErrorOrHangUpMask)) != 0) {
      ready_handlers.emplace_back(
          std::exchange(it->second.write_handler, nullptr));
      handlers_extracted = true;
    }
    ::epoll_event remaining{};
    remaining.data.fd = fd;
    remaining.events = (it->second.read_handler ? EPOLLIN : 0) |
                       (it->second.write_handler ? EPOLLOUT : 0);
    if (remaining.events == 0) {
      // Delete the fd from the epoll
      ::epoll_ctl(epoll_fd_.Get(), EPOLL_CTL_DEL, fd, nullptr);
      // No need to move handlers, just erase fd from pending_
      pending_.erase(it);
    } else if (handlers_extracted) {
      if (::epoll_ctl(epoll_fd_.Get(), EPOLL_CTL_MOD, fd, &remaining) == -1) {
        if (errno == EBADF || errno == ENOENT || errno == EPERM) {
          // EBADF / ENOENT then kernel doesn't have the fd
          // -> no need for EPOLL_CTL_DEL
          // Drop handlers outside to avoid re-registration of fd
          dropped.emplace_back(std::move(it->second));
          pending_.erase(it);
        } else {  // unlikely
          // Default action to delete
          ::epoll_ctl(epoll_fd_.Get(), EPOLL_CTL_DEL, fd, nullptr);
          FdState state = std::move(it->second);
          if (state.read_handler) {
            ready_handlers.emplace_back(std::move(state.read_handler));
          }
          if (state.write_handler) {
            ready_handlers.emplace_back(std::move(state.write_handler));
          }
          // Handlers already moved, no need to move anymore
          pending_.erase(it);
        }
      }
    }
  }
  return ready_handlers;
}

void EpollReactor::ErasePending(
    std::unordered_map<int, FdState>::iterator it) {
  FdState state = std::move(it->second);
  pending_.erase(it);
}

bool EpollReactor::HasPending() const {
  return !pending_.empty();
}

}  // namespace net
}  // namespace torrential
