#ifndef TORRENTIAL_CC_SRC_NET_UNIQUE_FD_H_
#define TORRENTIAL_CC_SRC_NET_UNIQUE_FD_H_

namespace torrential {
namespace net {

// RAII container for file descriptors.
class UniqueFd {
 public:
  // Default invalid fd
  static constexpr int kInvalidFd = -1;

  UniqueFd() = default;
  explicit UniqueFd(int fd) noexcept;

  // Not copyable
  UniqueFd(const UniqueFd&) = delete;
  UniqueFd& operator=(const UniqueFd&) = delete;

  // Movable
  UniqueFd(UniqueFd&&) noexcept;
  UniqueFd& operator=(UniqueFd&&) noexcept;

  ~UniqueFd();

  // Retrieve the fd holding, but not releasing the ownership.
  int Get() const noexcept;

  // Check if the container holding a valid fd or not.
  explicit operator bool() const noexcept;

  // Releasing the ownership of the fd.
  [[nodiscard]] int Release() noexcept;

  // Close the fd, and optionally hold a new one.
  // Supports self-reset
  void Reset(int new_fd = kInvalidFd) noexcept;

 private:
  int fd_ = kInvalidFd;
};

}  // namespace net
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_NET_UNIQUE_FD_H_
