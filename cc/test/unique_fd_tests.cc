#include "net/unique_fd.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <type_traits>

#include <gtest/gtest.h>

using ::torrential::net::UniqueFd;

namespace {
  bool IsFdOpen(int fd) {
    return ::fcntl(fd, F_GETFD) != -1 || errno != EBADF;
  }
}

TEST(UniqueFdTests, NonCopyable) {
  static_assert(!std::is_copy_constructible_v<UniqueFd>);
  static_assert(!std::is_copy_assignable_v<UniqueFd>);
}

TEST(UniqueFdTests, NoThrowMoves) {
  static_assert(std::is_nothrow_move_constructible_v<UniqueFd>);
  static_assert(std::is_nothrow_move_assignable_v<UniqueFd>);
}


TEST(UniqueFdTests, DefaultUniqueFdConstruct) {
  UniqueFd fd;
  ASSERT_EQ(fd.Get(), UniqueFd::kInvalidFd);
}

TEST(UniqueFdTests, NormalizedInvalidFd) {
  UniqueFd fd(-5);
  ASSERT_EQ(fd.Get(), UniqueFd::kInvalidFd);
}

TEST(UniqueFdTests, UniqueFdCloseFdOnReset) {
  int raw = ::eventfd(0, EFD_CLOEXEC);
  ASSERT_GE(raw, 0);

  UniqueFd unique_fd(raw);
  unique_fd.Reset();

  EXPECT_EQ(unique_fd.Get(), UniqueFd::kInvalidFd);
  EXPECT_FALSE(IsFdOpen(raw));
}

TEST(UniqueFdTests, UniqueFdCloseFdOnDestruction) {
  int raw = ::eventfd(0, EFD_CLOEXEC);
  ASSERT_GE(raw, 0);

  {
    UniqueFd fd(raw);
    EXPECT_TRUE(IsFdOpen(raw));
  }

  EXPECT_FALSE(IsFdOpen(raw));
}

TEST(UniqueFdTests, InvalidDefault) {
  UniqueFd fd;
  EXPECT_FALSE(fd);
}

TEST(UniqueFdTests, InvalidNegativeFd) {
  UniqueFd fd(-5);
  EXPECT_FALSE(fd);
}

TEST(UniqueFdTests, InvalidAfterReset) {
  UniqueFd fd(::eventfd(0, EFD_CLOEXEC));
  ASSERT_GE(fd.Get(), 0);
  fd.Reset();
  EXPECT_FALSE(fd);
}

TEST(UniqueFdTests, InvalidAfterReleased) {
  UniqueFd fd(::eventfd(0, EFD_CLOEXEC));
  ASSERT_GE(fd.Get(), 0);
  int raw = fd.Release();
  EXPECT_FALSE(fd);
  EXPECT_TRUE(IsFdOpen(raw));
  ::close(raw);
}

TEST(UniqueFdTests, ReleaseWhenInvalid) {
  UniqueFd fd(-5);
  int raw = fd.Release();
  EXPECT_EQ(raw, UniqueFd::kInvalidFd);
  EXPECT_FALSE(fd);
}

TEST(UniqueFdTests, InvalidAfterMoved) {
  UniqueFd first_fd(::eventfd(0, EFD_CLOEXEC));
  ASSERT_GE(first_fd.Get(), 0);
  UniqueFd second_fd(std::move(first_fd));
  EXPECT_FALSE(first_fd);
  EXPECT_TRUE(second_fd);
  EXPECT_TRUE(IsFdOpen(second_fd.Get()));
  UniqueFd third_fd(std::move(second_fd));
  EXPECT_FALSE(second_fd);
  EXPECT_TRUE(third_fd);
  EXPECT_TRUE(IsFdOpen(third_fd.Get()));
}

TEST(UniqueFdTests, MoveAssignment) {
  int fds[2];
  ASSERT_EQ(::pipe2(fds, O_CLOEXEC), 0);
  UniqueFd a(fds[0]);
  UniqueFd b(fds[1]);
  ASSERT_TRUE(IsFdOpen(a.Get()));
  ASSERT_TRUE(IsFdOpen(b.Get()));

  b = std::move(a);

  EXPECT_FALSE(a);
  EXPECT_EQ(a.Get(), UniqueFd::kInvalidFd);
  EXPECT_TRUE(b);
  EXPECT_EQ(b.Get(), fds[0]);
  EXPECT_TRUE(IsFdOpen(b.Get()));
  EXPECT_FALSE(IsFdOpen(fds[1]));
}

TEST(UniqueFdTests, ResetsOnDefault) {
  UniqueFd fd;
  EXPECT_FALSE(fd);
  EXPECT_EQ(fd.Get(), UniqueFd::kInvalidFd);
  fd.Reset();
  EXPECT_FALSE(fd);
  EXPECT_EQ(fd.Get(), UniqueFd::kInvalidFd);
}

TEST(UniqueFdTests, Resets) {
  int fds[2];
  ASSERT_EQ(::pipe2(fds, O_CLOEXEC), 0);
  UniqueFd fd(fds[0]);
  EXPECT_TRUE(fd);
  fd.Reset(fds[1]);
  EXPECT_TRUE(fd);
  EXPECT_FALSE(IsFdOpen(fds[0]));
  EXPECT_TRUE(IsFdOpen(fds[1]));
  fd.Reset();
  EXPECT_FALSE(fd);
  EXPECT_FALSE(IsFdOpen(fds[0]));
  EXPECT_FALSE(IsFdOpen(fds[1]));
  fd.Reset();
  EXPECT_FALSE(fd);
  EXPECT_FALSE(IsFdOpen(fds[0]));
  EXPECT_FALSE(IsFdOpen(fds[1]));
}

TEST(UniqueFdTests, SameFdReset) {
  int raw = ::eventfd(0, EFD_CLOEXEC);
  ASSERT_GE(raw, 0);
  UniqueFd fd(raw);
  EXPECT_TRUE(fd);
  EXPECT_TRUE(IsFdOpen(raw));
  fd.Reset(raw);
  EXPECT_TRUE(fd);
  EXPECT_TRUE(IsFdOpen(raw));
}

TEST(UniqueFdTests, ResetWithInvalidFd) {
  int raw = ::eventfd(0, EFD_CLOEXEC);
  ASSERT_GE(raw, 0);
  UniqueFd fd(raw);
  EXPECT_TRUE(fd);
  EXPECT_TRUE(IsFdOpen(raw));
  fd.Reset(-5);
  EXPECT_FALSE(fd);
  EXPECT_EQ(fd.Get(), UniqueFd::kInvalidFd);
  EXPECT_FALSE(IsFdOpen(raw));
}

TEST(UniqueFdTests, RestoreErrno) {
  int invalid_raw = ::eventfd(0, EFD_CLOEXEC);
  ASSERT_GE(invalid_raw, 0);
  ::close(invalid_raw);

  UniqueFd fd(invalid_raw);

  errno = EINVAL;  // Set errno to an unrelated value.

  fd.Reset();

  int after = errno;
  EXPECT_EQ(after, EINVAL);
  EXPECT_FALSE(IsFdOpen(invalid_raw));
  EXPECT_FALSE(fd);
}

