#include "net/epoll_reactor.h"
#include "net/unique_fd.h"

#include <cerrno>
#include <unistd.h>
#include <sys/resource.h>

#include <expected>
#include <system_error>

#include <gtest/gtest.h>

using ::torrential::net::EpollReactor;
using ::torrential::net::UniqueFd;

struct SysResourceEditor {
  static std::expected<SysResourceEditor, std::error_code> Create() {
    SysResourceEditor resource_editor;
    if (::getrlimit(RLIMIT_NOFILE, &resource_editor.old_limit_) == -1) {
      return std::unexpected(std::error_code(errno, std::generic_category()));
    }
    return resource_editor;
  };

  ~SysResourceEditor() {
    Reset();
  }

  [[nodiscard]] bool SetResourceLimit(int rlimit_cur) {
    rlimit new_rlimit_ = old_limit_;
    new_rlimit_.rlim_cur = rlimit_cur;
    return ::setrlimit(RLIMIT_NOFILE, &new_rlimit_) == 0;
  }

  void Reset() {
    ::setrlimit(RLIMIT_NOFILE, &old_limit_);
  }

  rlimit old_limit_{};
 private:
  SysResourceEditor() = default;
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
  ASSERT_TRUE(resource_editor->SetResourceLimit(64));

  std::vector<UniqueFd> dummy_fds;

  for (;;) {
    UniqueFd fd(::dup(STDIN_FILENO));
    if (fd) {
      dummy_fds.push_back(std::move(fd));
      continue;
    }
    ASSERT_EQ(errno, EMFILE);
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
