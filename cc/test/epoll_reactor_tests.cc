#include "net/epoll_reactor.h"

#include <fcntl.h>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <expected>
#include <latch>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "net/handler.h"
#include "net/unique_fd.h"
#include "result/result.h"

using ::torrential::net::EpollReactor;
using ::torrential::net::Handler;
using ::torrential::net::UniqueFd;
using ::torrential::result::Result;
using ::torrential::result::Status;

namespace {

struct Pipe {
  UniqueFd read_end;
  UniqueFd write_end;
};

Pipe MakeNonBlockingPipe() {
  int fds[2]{-1, -1};
  EXPECT_EQ(::pipe2(fds, O_NONBLOCK | O_CLOEXEC), 0);
  return Pipe{UniqueFd(fds[0]), UniqueFd(fds[1])};
}

std::array<UniqueFd, 2> MakeNonBlockingSocketPair() {
  int fds[2]{-1, -1};
  EXPECT_EQ(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
                         0, fds),
            0);
  return {UniqueFd(fds[0]), UniqueFd(fds[1])};
}

// Writes until the non-blocking fd returns EAGAIN/EWOULDBLOCK so EPOLLOUT
// is not immediately ready.
void FillUntilWouldBlock(int fd) {
  std::array<std::byte, 4096> chunk{};
  for (int i = 0; i < 1024; ++i) {
    ssize_t n = ::write(fd, chunk.data(), chunk.size());
    if (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return;
    }
    ASSERT_GT(n, 0);
  }
  FAIL() << "Failed to fill non-blocking fd buffer within limit";
}

void DrainAll(int fd) {
  std::array<std::byte, 4096> chunk{};
  for (;;) {
    ssize_t n = ::read(fd, chunk.data(), chunk.size());
    if (n > 0) {
      continue;
    }
    if (n == 0 || (n == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))) {
      return;
    }
    ASSERT_EQ(errno, EINTR);
  }
}

void RunAll(std::vector<Handler>& handlers) {
  for (Handler& handler : handlers) {
    handler();
  }
}

// Runs a callback on destruction to simulate a handler owning an RAII resource
// whose destructor accesses or mutates EpollReactor when a pending entry is
// dropped.
struct OnDestroy {
  Handler callback;

  explicit OnDestroy(Handler cb) : callback(std::move(cb)) {}
  OnDestroy(const OnDestroy&) = delete;
  OnDestroy& operator=(const OnDestroy&) = delete;
  OnDestroy(OnDestroy&& other) noexcept
      : callback(std::exchange(other.callback, nullptr)) {}
  OnDestroy& operator=(OnDestroy&& other) noexcept {
    if (this != &other) {
      if (callback) {
        callback();
      }
      callback = std::exchange(other.callback, nullptr);
    }
    return *this;
  }
  ~OnDestroy() {
    if (callback) {
      callback();
    }
  }
};

}  // namespace

struct SysResourceEditor {
  static std::expected<SysResourceEditor, std::error_code> Create() {
    SysResourceEditor resource_editor;
    if (::getrlimit(RLIMIT_NOFILE, &resource_editor.old_limit_) == -1) {
      return std::unexpected(std::error_code(errno, std::generic_category()));
    }
    return resource_editor;
  }

  // Non-copyable
  SysResourceEditor(const SysResourceEditor&) = delete;
  SysResourceEditor& operator=(const SysResourceEditor&) = delete;

  // Movable
  SysResourceEditor(SysResourceEditor&& that) noexcept {
    this->old_limit_ = that.old_limit_;
    this->active_ = std::exchange(that.active_, false);

  }

  SysResourceEditor& operator=(SysResourceEditor&& that) noexcept {
    if (this == &that) {
      return *this;
    }
    Reset();
    old_limit_ = that.old_limit_;
    active_ = std::exchange(that.active_, false);
    return *this;
  }

  ~SysResourceEditor() {
    Reset();
  }

  [[nodiscard]] bool SetResourceLimit(rlim_t rlimit_cur) {
    rlimit new_rlimit_ = old_limit_;
    new_rlimit_.rlim_cur = rlimit_cur;
    return ::setrlimit(RLIMIT_NOFILE, &new_rlimit_) == 0;
  }

  void Reset() {
    if (std::exchange(active_, false)) {
      ::setrlimit(RLIMIT_NOFILE, &old_limit_);
    }
  }

  rlimit old_limit_{};
 private:
  SysResourceEditor() = default;
  bool active_ = true;
};

TEST(EpollReactorTests, SuccessfullyCreateEpollReactor) {
  std::expected<EpollReactor, std::error_code> epoll_reactor =
      EpollReactor::Create();
  EXPECT_TRUE(epoll_reactor.has_value());
}

TEST(EpollReactorTests, FailedCreatingWakeupFd) {
  std::expected<SysResourceEditor, std::error_code> resource_editor =
      SysResourceEditor::Create();
  ASSERT_TRUE(resource_editor);
  ASSERT_TRUE(resource_editor->SetResourceLimit(0));
  std::expected<EpollReactor, std::error_code> epoll_reactor =
      EpollReactor::Create();
  ASSERT_TRUE(!epoll_reactor);
  EXPECT_EQ(epoll_reactor.error(), std::errc::too_many_files_open);
}

TEST(EpollReactorTests, FailedCreatingEpollFd) {
  std::expected<SysResourceEditor, std::error_code> resource_editor =
      SysResourceEditor::Create();
  ASSERT_TRUE(resource_editor);
  ASSERT_TRUE(resource_editor->SetResourceLimit(128));

  std::vector<UniqueFd> dummy_fds;

  for (;;) {
    UniqueFd fd(::dup(STDIN_FILENO));
    if (fd) {
      dummy_fds.push_back(std::move(fd));
      continue;
    }
    ASSERT_EQ(errno, EMFILE);
    ASSERT_FALSE(dummy_fds.empty());
    dummy_fds.pop_back();
    break;
  }

  std::expected<EpollReactor, std::error_code> epoll_reactor =
      EpollReactor::Create();
  // Epoll Fd should failed due to EMFILE
  ASSERT_TRUE(!epoll_reactor);
  EXPECT_EQ(epoll_reactor.error(), std::errc::too_many_files_open);

  // As the wakeup fd should be cleaned up, we should be able to create another fd.
  UniqueFd another_fd(::dup(STDIN_FILENO));
  EXPECT_TRUE(another_fd);
}

TEST(EpollReactorTests, NonCopyableAndNoThrowMovable) {
  static_assert(!std::is_copy_constructible_v<EpollReactor>);
  static_assert(!std::is_copy_assignable_v<EpollReactor>);
  static_assert(std::is_nothrow_move_constructible_v<EpollReactor>);
  static_assert(std::is_nothrow_move_assignable_v<EpollReactor>);
}

TEST(EpollReactorTests, InitialStateHasNoPendingAndWaitZeroReturnsEmpty) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);
  EXPECT_FALSE(reactor->HasPending());

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
}

TEST(EpollReactorTests, WaitExpiresOnShortTimeout) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  ASSERT_TRUE(reactor->RegisterRead(pipe.read_end.Get(), []() {}));

  Result<std::vector<Handler>> ready = reactor->Wait(10);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
  EXPECT_TRUE(reactor->HasPending());
}

TEST(EpollReactorTests, RegisterNullHandlerReturnsInvalidArgument) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();

  Status read_status = reactor->RegisterRead(pipe.read_end.Get(), nullptr);
  ASSERT_FALSE(read_status);
  EXPECT_EQ(read_status.error(), std::errc::invalid_argument);

  Status write_status = reactor->RegisterWrite(pipe.write_end.Get(), nullptr);
  ASSERT_FALSE(write_status);
  EXPECT_EQ(write_status.error(), std::errc::invalid_argument);

  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, RegisterInvalidFdReturnsBadFileDescriptor) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Status read_status = reactor->RegisterRead(-1, []() {});
  ASSERT_FALSE(read_status);
  EXPECT_EQ(read_status.error(), std::errc::bad_file_descriptor);

  Status write_status = reactor->RegisterWrite(-1, []() {});
  ASSERT_FALSE(write_status);
  EXPECT_EQ(write_status.error(), std::errc::bad_file_descriptor);

  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, DuplicateDirectionReturnsAlreadyAndKeepsOriginal) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  int original_calls = 0;
  int duplicate_calls = 0;

  ASSERT_TRUE(reactor->RegisterRead(pipe.read_end.Get(),
                                    [&]() { ++original_calls; }));
  Status dup_read = reactor->RegisterRead(pipe.read_end.Get(),
                                          [&]() { ++duplicate_calls; });
  ASSERT_FALSE(dup_read);
  EXPECT_EQ(dup_read.error(), std::errc::device_or_resource_busy);

  ASSERT_TRUE(reactor->RegisterWrite(pipe.write_end.Get(), []() {}));
  Status dup_write = reactor->RegisterWrite(pipe.write_end.Get(), []() {});
  ASSERT_FALSE(dup_write);
  EXPECT_EQ(dup_write.error(), std::errc::device_or_resource_busy);

  const char byte = 'x';
  ASSERT_EQ(::write(pipe.write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  RunAll(*ready);

  EXPECT_EQ(original_calls, 1);
  EXPECT_EQ(duplicate_calls, 0);
}

TEST(EpollReactorTests, PipeReadReadinessIsOneShotAndCanReRegister) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  int calls = 0;
  ASSERT_TRUE(reactor->RegisterRead(pipe.read_end.Get(), [&]() { ++calls; }));
  EXPECT_TRUE(reactor->HasPending());

  // Not readable yet.
  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
  EXPECT_TRUE(reactor->HasPending());

  // Make readable.
  const char byte = 'a';
  ASSERT_EQ(::write(pipe.write_end.Get(), &byte, 1), 1);

  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  EXPECT_FALSE(reactor->HasPending());
  RunAll(*ready);
  EXPECT_EQ(calls, 1);

  // Even without draining the pipe, the one-shot registration must not re-fire.
  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());

  // Re-registering while data is still unread fires immediately (level-triggered).
  ASSERT_TRUE(reactor->RegisterRead(pipe.read_end.Get(), [&]() { ++calls; }));
  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(calls, 2);
}

TEST(EpollReactorTests, PipeWriteReadinessBlocksUntilDrained) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  FillUntilWouldBlock(pipe.write_end.Get());

  int calls = 0;
  ASSERT_TRUE(reactor->RegisterWrite(pipe.write_end.Get(), [&]() { ++calls; }));

  // Buffer is full, so write must not be ready yet.
  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
  EXPECT_TRUE(reactor->HasPending());

  // Draining makes the write end ready.
  DrainAll(pipe.read_end.Get());

  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  EXPECT_FALSE(reactor->HasPending());
  RunAll(*ready);
  EXPECT_EQ(calls, 1);

  // One-shot: does not fire again.
  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
}

TEST(EpollReactorTests, SimultaneousReadAndWriteFireIndependently) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  auto sockets = MakeNonBlockingSocketPair();
  int read_calls = 0;
  int write_calls = 0;

  ASSERT_TRUE(
      reactor->RegisterRead(sockets[0].Get(), [&]() { ++read_calls; }));
  ASSERT_TRUE(
      reactor->RegisterWrite(sockets[0].Get(), [&]() { ++write_calls; }));
  EXPECT_TRUE(reactor->HasPending());

  // Only write is ready initially.
  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(write_calls, 1);
  EXPECT_EQ(read_calls, 0);
  EXPECT_TRUE(reactor->HasPending());

  // Write interest must have been cleared while read stays registered.
  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());

  // Writing from the peer triggers the remaining read handler.
  const char byte = 'z';
  ASSERT_EQ(::write(sockets[1].Get(), &byte, 1), 1);

  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(read_calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, SimultaneousReadAndWriteBothReadyAtOnce) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  auto sockets = MakeNonBlockingSocketPair();
  const char byte = 'b';
  ASSERT_EQ(::write(sockets[1].Get(), &byte, 1), 1);

  int read_calls = 0;
  int write_calls = 0;
  ASSERT_TRUE(
      reactor->RegisterRead(sockets[0].Get(), [&]() { ++read_calls; }));
  ASSERT_TRUE(
      reactor->RegisterWrite(sockets[0].Get(), [&]() { ++write_calls; }));

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 2);
  RunAll(*ready);

  EXPECT_EQ(read_calls, 1);
  EXPECT_EQ(write_calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, MultipleFdsReadyInSingleWait) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  std::array<Pipe, 3> pipes = {
      MakeNonBlockingPipe(),
      MakeNonBlockingPipe(),
      MakeNonBlockingPipe(),
  };
  std::array<int, 3> calls{0, 0, 0};

  for (int i = 0; i < 3; ++i) {
    ASSERT_TRUE(reactor->RegisterRead(pipes[i].read_end.Get(),
                                      [&calls, i]() { ++calls[i]; }));
  }

  const char byte = 'm';
  ASSERT_EQ(::write(pipes[0].write_end.Get(), &byte, 1), 1);
  ASSERT_EQ(::write(pipes[2].write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 2);
  RunAll(*ready);

  EXPECT_EQ(calls[0], 1);
  EXPECT_EQ(calls[1], 0);
  EXPECT_EQ(calls[2], 1);
  EXPECT_TRUE(reactor->HasPending());

  ASSERT_EQ(::write(pipes[1].write_end.Get(), &byte, 1), 1);
  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);

  EXPECT_EQ(calls[1], 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, MoreThanMaxEventsPerWaitDrainsAcrossWaits) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  constexpr int kTotalFds = EpollReactor::kMaxEventsPerWait + 4;
  std::vector<UniqueFd> efds;
  efds.reserve(kTotalFds);
  std::vector<int> calls(kTotalFds, 0);

  for (int i = 0; i < kTotalFds; ++i) {
    UniqueFd efd(::eventfd(1, EFD_NONBLOCK | EFD_CLOEXEC));
    ASSERT_TRUE(efd);
    ASSERT_TRUE(reactor->RegisterRead(efd.Get(), [&calls, i]() { ++calls[i]; }));
    efds.push_back(std::move(efd));
  }

  Result<std::vector<Handler>> first_batch = reactor->Wait(0);
  ASSERT_TRUE(first_batch);
  EXPECT_EQ(first_batch->size(), EpollReactor::kMaxEventsPerWait);
  EXPECT_TRUE(reactor->HasPending());
  RunAll(*first_batch);

  Result<std::vector<Handler>> second_batch = reactor->Wait(0);
  ASSERT_TRUE(second_batch);
  EXPECT_EQ(second_batch->size(), kTotalFds - EpollReactor::kMaxEventsPerWait);
  EXPECT_FALSE(reactor->HasPending());
  RunAll(*second_batch);

  for (int i = 0; i < kTotalFds; ++i) {
    EXPECT_EQ(calls[i], 1);
  }
}

TEST(EpollReactorTests, PeerCloseTriggersReadHandlerOnHangup) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  int read_calls = 0;
  ASSERT_TRUE(
      reactor->RegisterRead(pipe.read_end.Get(), [&]() { ++read_calls; }));

  pipe.write_end.Reset();

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);

  EXPECT_EQ(read_calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, ClosedReadEndTriggersWriteHandlerOnError) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  FillUntilWouldBlock(pipe.write_end.Get());

  int write_calls = 0;
  ASSERT_TRUE(
      reactor->RegisterWrite(pipe.write_end.Get(), [&]() { ++write_calls; }));

  // Confirm EPOLLOUT is not set before closing read end.
  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());

  // Closing the read end triggers EPOLLERR on the write end.
  pipe.read_end.Reset();

  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);

  EXPECT_EQ(write_calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, HangupWakesBothReadAndWriteHandlers) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  auto sockets = MakeNonBlockingSocketPair();
  int buf_size = 4096;
  ASSERT_EQ(::setsockopt(sockets[0].Get(), SOL_SOCKET, SO_SNDBUF, &buf_size,
                         sizeof(buf_size)),
            0);
  FillUntilWouldBlock(sockets[0].Get());

  int read_calls = 0;
  int write_calls = 0;
  ASSERT_TRUE(
      reactor->RegisterRead(sockets[0].Get(), [&]() { ++read_calls; }));
  ASSERT_TRUE(
      reactor->RegisterWrite(sockets[0].Get(), [&]() { ++write_calls; }));

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());

  sockets[1].Reset();

  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 2);
  RunAll(*ready);

  EXPECT_EQ(read_calls, 1);
  EXPECT_EQ(write_calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, RemoveCancelsPendingHandlersAndAllowsReRegister) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  auto sockets = MakeNonBlockingSocketPair();
  int read_calls = 0;
  int write_calls = 0;

  ASSERT_TRUE(
      reactor->RegisterRead(sockets[0].Get(), [&]() { ++read_calls; }));
  ASSERT_TRUE(
      reactor->RegisterWrite(sockets[0].Get(), [&]() { ++write_calls; }));
  EXPECT_TRUE(reactor->HasPending());

  reactor->Remove(sockets[0].Get());
  EXPECT_FALSE(reactor->HasPending());

  // Even when both readable and writable, removed handlers must not fire.
  const char byte = 'r';
  ASSERT_EQ(::write(sockets[1].Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
  EXPECT_EQ(read_calls, 0);
  EXPECT_EQ(write_calls, 0);

  // Re-registering after Remove works cleanly.
  ASSERT_TRUE(
      reactor->RegisterRead(sockets[0].Get(), [&]() { ++read_calls; }));
  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(read_calls, 1);
}

TEST(EpollReactorTests, RemoveNonExistentFdIsNoOpAndPreservesOthers) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  reactor->Remove(-1);
  reactor->Remove(9999);
  EXPECT_FALSE(reactor->HasPending());

  Pipe pipe1 = MakeNonBlockingPipe();
  Pipe pipe2 = MakeNonBlockingPipe();
  int calls1 = 0;
  int calls2 = 0;

  ASSERT_TRUE(reactor->RegisterRead(pipe1.read_end.Get(), [&]() { ++calls1; }));
  ASSERT_TRUE(reactor->RegisterRead(pipe2.read_end.Get(), [&]() { ++calls2; }));

  reactor->Remove(pipe1.read_end.Get());
  EXPECT_TRUE(reactor->HasPending());

  const char byte = 'k';
  ASSERT_EQ(::write(pipe1.write_end.Get(), &byte, 1), 1);
  ASSERT_EQ(::write(pipe2.write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);

  EXPECT_EQ(calls1, 0);
  EXPECT_EQ(calls2, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, WakeBeforeWaitCoalescesAndDrains) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  reactor->Wake();
  reactor->Wake();
  reactor->Wake();

  Result<std::vector<Handler>> ready = reactor->Wait(-1);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());

  // Wakeup fd should now be drained, so Wait(0) returns empty cleanly.
  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
}

TEST(EpollReactorTests, CrossThreadWakeUnblocksWait) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  std::latch waiter_ready(1);
  Result<std::vector<Handler>> wait_result;

  std::jthread waiter([&]() {
    waiter_ready.count_down();
    wait_result = reactor->Wait(-1);
  });

  waiter_ready.wait();
  reactor->Wake();
  waiter.join();

  ASSERT_TRUE(wait_result);
  EXPECT_TRUE(wait_result->empty());
}

TEST(EpollReactorTests, WakeAndReadyFdReturnedTogether) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  int calls = 0;
  ASSERT_TRUE(reactor->RegisterRead(pipe.read_end.Get(), [&]() { ++calls; }));

  const char byte = 'w';
  ASSERT_EQ(::write(pipe.write_end.Get(), &byte, 1), 1);
  reactor->Wake();

  Result<std::vector<Handler>> ready = reactor->Wait(-1);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, MoveTransfersPendingRegistrations) {
  Result<EpollReactor> reactor1 = EpollReactor::Create();
  ASSERT_TRUE(reactor1);

  Pipe pipe = MakeNonBlockingPipe();
  int calls = 0;
  ASSERT_TRUE(reactor1->RegisterRead(pipe.read_end.Get(), [&]() { ++calls; }));

  EpollReactor reactor2(std::move(*reactor1));
  EXPECT_TRUE(reactor2.HasPending());

  Result<EpollReactor> reactor3 = EpollReactor::Create();
  ASSERT_TRUE(reactor3);
  *reactor3 = std::move(reactor2);
  EXPECT_TRUE(reactor3->HasPending());

  const char byte = 'v';
  ASSERT_EQ(::write(pipe.write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor3->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(calls, 1);
  EXPECT_FALSE(reactor3->HasPending());
}

TEST(EpollReactorTests, RegisterSecondDirectionOnClosedFdCleansUpPending) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  const int raw_fd = pipe.read_end.Get();
  ASSERT_TRUE(reactor->RegisterRead(raw_fd, []() {}));
  EXPECT_TRUE(reactor->HasPending());

  // Close fd without calling Remove(), then attempt to register write on it.
  pipe.read_end.Reset();

  Status status = reactor->RegisterWrite(raw_fd, []() {});
  ASSERT_FALSE(status);
  EXPECT_EQ(status.error(), std::errc::bad_file_descriptor);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests,
     RemoveHandlerDestructorSeesCompletedEraseAndCanModifyReactor) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  constexpr int kExtraFds = 32;
  std::vector<UniqueFd> extra_fds;
  extra_fds.reserve(kExtraFds);
  for (int i = 0; i < kExtraFds; ++i) {
    UniqueFd efd(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC));
    ASSERT_TRUE(efd);
    extra_fds.push_back(std::move(efd));
  }

  bool destroyed = false;
  bool has_pending_during_destroy = true;
  bool all_extra_registered = true;
  int re_registered_calls = 0;
  Status re_register_status;

  OnDestroy guard([&]() {
    destroyed = true;
    has_pending_during_destroy = reactor->HasPending();
    // Re-entrant self-remove should be a harmless no-op.
    reactor->Remove(pipe.read_end.Get());
    // Re-registering the same fd and inserting enough fds to force a rehash
    // must be safe once pending_.erase() has completed.
    re_register_status = reactor->RegisterRead(
        pipe.read_end.Get(), [&]() { ++re_registered_calls; });
    for (const UniqueFd& efd : extra_fds) {
      if (!reactor->RegisterRead(efd.Get(), []() {})) {
        all_extra_registered = false;
      }
    }
  });

  ASSERT_TRUE(reactor->RegisterRead(
      pipe.read_end.Get(), [guard = std::move(guard)]() { (void)guard; }));
  EXPECT_FALSE(destroyed);

  reactor->Remove(pipe.read_end.Get());

  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(has_pending_during_destroy);
  ASSERT_TRUE(re_register_status);
  EXPECT_TRUE(all_extra_registered);
  EXPECT_TRUE(reactor->HasPending());

  const char byte = 'd';
  ASSERT_EQ(::write(pipe.write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(re_registered_calls, 1);
}

TEST(EpollReactorTests, RemoveHandlerDestructorCanRemoveAnotherPendingFd) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe1 = MakeNonBlockingPipe();
  Pipe pipe2 = MakeNonBlockingPipe();

  bool destroyed = false;
  bool has_pending_after_removing_other = true;
  int pipe2_calls = 0;

  OnDestroy guard([&]() {
    destroyed = true;
    reactor->Remove(pipe2.read_end.Get());
    has_pending_after_removing_other = reactor->HasPending();
  });

  ASSERT_TRUE(reactor->RegisterRead(
      pipe1.read_end.Get(), [guard = std::move(guard)]() { (void)guard; }));
  ASSERT_TRUE(
      reactor->RegisterRead(pipe2.read_end.Get(), [&]() { ++pipe2_calls; }));

  reactor->Remove(pipe1.read_end.Get());

  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(has_pending_after_removing_other);
  EXPECT_FALSE(reactor->HasPending());

  const char byte = 'o';
  ASSERT_EQ(::write(pipe2.write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  EXPECT_TRUE(ready->empty());
  EXPECT_EQ(pipe2_calls, 0);
}

TEST(EpollReactorTests,
     WaitModFailureHandlerDestructorSeesCompletedEraseAndCanModifyReactor) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  auto sockets = MakeNonBlockingSocketPair();
  Pipe other_pipe = MakeNonBlockingPipe();
  const int raw_fd = sockets[0].Get();
  UniqueFd dup_fd(::dup(raw_fd));
  ASSERT_TRUE(dup_fd);

  bool destroyed = false;
  bool has_pending_during_destroy = true;
  int write_calls = 0;
  int other_calls = 0;
  Status re_register_status;

  OnDestroy guard([&]() {
    destroyed = true;
    has_pending_during_destroy = reactor->HasPending();
    reactor->Remove(raw_fd);
    re_register_status = reactor->RegisterRead(other_pipe.read_end.Get(),
                                               [&]() { ++other_calls; });
  });

  ASSERT_TRUE(reactor->RegisterRead(
      raw_fd, [guard = std::move(guard)]() { (void)guard; }));
  ASSERT_TRUE(reactor->RegisterWrite(raw_fd, [&]() { ++write_calls; }));
  EXPECT_FALSE(destroyed);

  // Close raw_fd while dup_fd keeps the underlying open file description in
  // epoll. Wait(0) will observe EPOLLOUT on raw_fd, extract write_handler,
  // and fail EPOLL_CTL_MOD with EBADF while read_handler is still live.
  sockets[0].Reset();

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  dup_fd.Reset();

  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(write_calls, 1);

  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(has_pending_during_destroy);
  ASSERT_TRUE(re_register_status);
  EXPECT_TRUE(reactor->HasPending());

  const char byte = 'w';
  ASSERT_EQ(::write(other_pipe.write_end.Get(), &byte, 1), 1);

  ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(other_calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests,
     RegisterSecondDirectionOnClosedFdHandlerDestructorSeesCompletedErase) {
  Result<EpollReactor> reactor = EpollReactor::Create();
  ASSERT_TRUE(reactor);

  Pipe pipe = MakeNonBlockingPipe();
  Pipe other_pipe = MakeNonBlockingPipe();
  const int raw_fd = pipe.read_end.Get();

  bool destroyed = false;
  bool has_pending_during_destroy = true;
  int other_calls = 0;
  Status re_register_status;

  OnDestroy guard([&]() {
    destroyed = true;
    has_pending_during_destroy = reactor->HasPending();
    reactor->Remove(raw_fd);
    re_register_status = reactor->RegisterRead(other_pipe.read_end.Get(),
                                               [&]() { ++other_calls; });
  });

  ASSERT_TRUE(reactor->RegisterRead(
      raw_fd, [guard = std::move(guard)]() { (void)guard; }));
  EXPECT_FALSE(destroyed);

  pipe.read_end.Reset();

  Status status = reactor->RegisterWrite(raw_fd, []() {});
  ASSERT_FALSE(status);
  EXPECT_EQ(status.error(), std::errc::bad_file_descriptor);

  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(has_pending_during_destroy);
  ASSERT_TRUE(re_register_status);
  EXPECT_TRUE(reactor->HasPending());

  const char byte = 'r';
  ASSERT_EQ(::write(other_pipe.write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = reactor->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(other_calls, 1);
  EXPECT_FALSE(reactor->HasPending());
}

TEST(EpollReactorTests, MoveAssignFlushesOldPendingBeforeMovingFds) {
  Result<EpollReactor> dest = EpollReactor::Create();
  Result<EpollReactor> src = EpollReactor::Create();
  ASSERT_TRUE(dest);
  ASSERT_TRUE(src);

  Pipe dest_pipe = MakeNonBlockingPipe();
  Pipe src_pipe = MakeNonBlockingPipe();

  int src_calls = 0;
  ASSERT_TRUE(
      src->RegisterRead(src_pipe.read_end.Get(), [&]() { ++src_calls; }));

  bool first_destroyed = false;
  bool second_destroyed = false;
  bool has_pending_during_destroy = true;
  Status re_register_status;

  OnDestroy guard([&]() {
    first_destroyed = true;
    has_pending_during_destroy = dest->HasPending();
    // With default move assignment, epoll_fd_ is moved from src before old
    // pending_ handlers are destroyed, so src_pipe is already in dest's epoll
    // instance (EEXIST) and pending_ is mid-assignment rather than flushed.
    OnDestroy second_guard([&]() { second_destroyed = true; });
    re_register_status = dest->RegisterRead(
        src_pipe.read_end.Get(),
        [second_guard = std::move(second_guard)]() { (void)second_guard; });
  });

  ASSERT_TRUE(dest->RegisterRead(
      dest_pipe.read_end.Get(), [guard = std::move(guard)]() { (void)guard; }));

  *dest = std::move(*src);

  EXPECT_TRUE(first_destroyed);
  EXPECT_FALSE(has_pending_during_destroy);
  ASSERT_FALSE(re_register_status);
  EXPECT_TRUE(re_register_status.error() == std::errc::bad_file_descriptor);
  EXPECT_TRUE(second_destroyed);
  EXPECT_TRUE(dest->HasPending());

  const char byte = 'm';
  ASSERT_EQ(::write(src_pipe.write_end.Get(), &byte, 1), 1);

  Result<std::vector<Handler>> ready = dest->Wait(0);
  ASSERT_TRUE(ready);
  ASSERT_EQ(ready->size(), 1);
  RunAll(*ready);
  EXPECT_EQ(src_calls, 1);
  EXPECT_FALSE(dest->HasPending());
}

TEST(EpollReactorTests, DestructorFlushesPendingAndHandlesReRegistration) {
  Pipe pipe1 = MakeNonBlockingPipe();
  Pipe pipe2 = MakeNonBlockingPipe();

  bool first_destroyed = false;
  bool second_destroyed = false;
  bool has_pending_during_destroy = true;
  Status re_register_status;

  {
    Result<EpollReactor> reactor_res = EpollReactor::Create();
    ASSERT_TRUE(reactor_res);
    EpollReactor reactor = std::move(*reactor_res);

    OnDestroy guard([&]() {
      first_destroyed = true;
      has_pending_during_destroy = reactor.HasPending();
      // With a default destructor, pending_ is mid-destruction here (not
      // exchanged out) and newly registered handlers are not flushed.
      reactor.Remove(pipe1.read_end.Get());
      OnDestroy second_guard([&]() { second_destroyed = true; });
      re_register_status = reactor.RegisterRead(
          pipe2.read_end.Get(),
          [second_guard = std::move(second_guard)]() { (void)second_guard; });
    });

    ASSERT_TRUE(reactor.RegisterRead(
        pipe1.read_end.Get(), [guard = std::move(guard)]() { (void)guard; }));
    EXPECT_FALSE(first_destroyed);
  }

  EXPECT_TRUE(first_destroyed);
  EXPECT_FALSE(has_pending_during_destroy);
  ASSERT_FALSE(re_register_status);
  EXPECT_TRUE(re_register_status.error() == std::errc::bad_file_descriptor);
  EXPECT_TRUE(second_destroyed);
}
