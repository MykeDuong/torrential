#include "net/unique_fd.h"

#include <cerrno>
#include <unistd.h>

#include <utility>

namespace torrential {
namespace net {

UniqueFd::UniqueFd(int fd) noexcept : fd_(fd >= 0 ? fd : kInvalidFd) {}

UniqueFd::UniqueFd(UniqueFd&& old_fd) noexcept
    : fd_(std::exchange(old_fd.fd_, kInvalidFd)) {}

UniqueFd& UniqueFd::operator=(UniqueFd&& old_fd) noexcept {
  if (this != &old_fd) { Reset(old_fd.Release()); }
  return *this;
}

UniqueFd::~UniqueFd() {
  Reset();
}

int UniqueFd::Get() const noexcept {
  return fd_;
}

UniqueFd::operator bool() const noexcept {
  return fd_ >= 0;
}

int UniqueFd::Release() noexcept {
  return std::exchange(fd_, kInvalidFd);
}

void UniqueFd::Reset(int new_fd) noexcept {
  if (fd_ == new_fd) { return; }
  if (fd_ >= 0) {
    // Save & restore errno as well
    int old_errno = errno;
    ::close(fd_);
    errno = old_errno;
  }
  fd_ = new_fd >= 0 ? new_fd : kInvalidFd;
}

}  // namespace net
}  // namespace torrential
