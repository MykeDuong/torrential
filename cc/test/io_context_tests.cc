#include <array>
#include <latch>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "net/io_context.h"

using ::torrential::net::IoContext;
using WorkGuard = ::torrential::net::IoContext::WorkGuard;
using Handler = ::torrential::net::IoContext::Handler;

TEST(IoContextTests, FifoTest) {
  constexpr int num_handlers = 5;

  std::array<Handler, num_handlers> handlers;

  std::vector<int> results;

  IoContext context;

  for (int i = 0; i < num_handlers; i++) {
    handlers[i] = [i, &results]() -> void {
        results.push_back(i);
    };
  }

  for (int i = 0; i < num_handlers; i++) {
    context.Post(std::move(handlers[i]));
  }
  EXPECT_EQ(context.Run(), num_handlers);

  EXPECT_EQ(results.size(), num_handlers);

  for (int i = 0; i < num_handlers; i++) {
    EXPECT_EQ(results[i], i);
  }
}

TEST(IoContextTests, HandlerPostingAnotherHandler) {
  IoContext context;

  std::vector<int> results;

  Handler parent_handler = [&context, &results](){
    context.Post([&results](){ results.push_back(1); });
    results.push_back(0);
  };

  context.Post(std::move(parent_handler));
  EXPECT_EQ(context.Run(), 2);

  EXPECT_EQ(results.size(), 2);

  for (int i = 0; i < 2; i++) {
    EXPECT_EQ(results[i], i);
  }
}


TEST(IoContextTests, PostNullptr) {
  IoContext context;
  int result = 0;
  constexpr int expected_result = 43;

  context.Post([&]() -> void { result = expected_result; });
  EXPECT_EQ(context.GetReadyHandlerCount(), 1);

  context.Post(nullptr);
  EXPECT_EQ(context.GetReadyHandlerCount(), 1);

  EXPECT_EQ(context.Run(), 1);
  EXPECT_EQ(result, expected_result);
}

TEST(IoContextTests, StopHandler) {
  IoContext context;

  constexpr int num_pre_stop_handlers = 4;
  constexpr int num_post_stop_handlers = 9;

  std::vector<Handler> pre_stop_handlers;
  std::vector<Handler> post_stop_handlers;
  std::vector<int> results;

  for (int i = 0; i < num_pre_stop_handlers; i++) {
    pre_stop_handlers.push_back([i, &results]() -> void {
        results.push_back(i);
    });
  }

  for (int i = 0; i < num_post_stop_handlers; i++) {
    post_stop_handlers.push_back([i, &results]() -> void {
        results.push_back(i + num_pre_stop_handlers);
    });
  }

  for (int i = 0; i < num_pre_stop_handlers; i++) {
    context.Post(std::move(pre_stop_handlers[i]));
  }
  context.Post(([&context]() -> void {
      context.Stop();
  }));
  for (int i = 0; i < num_post_stop_handlers; i++) {
    context.Post(std::move(post_stop_handlers[i]));
  }
  EXPECT_EQ(context.Run(), num_pre_stop_handlers + /* Stop Handler */ 1);
  EXPECT_TRUE(context.Stopped());
  EXPECT_EQ(context.GetReadyHandlerCount(), num_post_stop_handlers);

  EXPECT_EQ(results.size(), num_pre_stop_handlers);

  context.Restart();
  EXPECT_EQ(context.Run(), num_post_stop_handlers);

  EXPECT_EQ(results.size(), num_pre_stop_handlers + num_post_stop_handlers);
  for (int i = 0; i < num_pre_stop_handlers + num_post_stop_handlers; i++) {
    EXPECT_EQ(results[i], i);
  }
}

TEST(IoContextTests, TwoThreads) {
  IoContext context;


  // Lock the stages
  std::latch guard_created(1);
  std::latch handler_completed(1);


  //result 
  bool result = false;

  std::jthread guard_holder([&]() -> void {
      WorkGuard guard(context);
      guard_created.count_down();

      context.Post([&]() -> void {
          result = true;
          handler_completed.count_down();
      });

      handler_completed.wait();
  });

  std::jthread worker([&]() -> void {
      guard_created.wait();
      EXPECT_EQ(context.Run(), 1);
  });
  guard_holder.join();
  worker.join();

  EXPECT_TRUE(result) ;
}

TEST(IoContextTests, CrossThreadStop) {
  IoContext context;
  WorkGuard guard(context);

  std::latch worker_started(1);

  std::jthread worker([&context]() -> void { 
      EXPECT_EQ(context.Run(), 1);
  });

  std::jthread stop_signal([&]() -> void {
      context.Post([&]() -> void {
          worker_started.count_down();
      });
      worker_started.wait();
      context.Stop();
  });
  worker.join();
  stop_signal.join();

  EXPECT_TRUE(context.Stopped());
}

TEST(IoContextTests, HandlerCapturingMoveOnlyType) {
  constexpr int expected_result = 4;
  int result = -1;

  struct MoveHandler {
    MoveHandler(std::unique_ptr<int>&& ptr, int& result)
        : ptr(std::move(ptr)), result(result) {};
    void operator()(void) { result = *ptr; };

    std::unique_ptr<int> ptr;
    int& result;
  };

  auto move_type = std::make_unique<int>(expected_result);
  MoveHandler handler(std::move(move_type), result);

  IoContext context;


  // Run MoveHandler
  context.Post(std::move(handler));
  EXPECT_EQ(context.Run(), 1);

  EXPECT_EQ(result, expected_result);
}

TEST(IoContextTests, PollWithoutWorkGuard) {
  constexpr int num_handlers = 5;

  std::array<Handler, num_handlers> handlers;

  std::vector<int> results;

  IoContext context;

  for (int i = 0; i < num_handlers; i++) {
    handlers[i] = [i, &results]() -> void {
        results.push_back(i);
    };
  }

  for (int i = 0; i < num_handlers; i++) {
    context.Post(std::move(handlers[i]));
  }
  EXPECT_EQ(context.Poll(), num_handlers);

  EXPECT_EQ(results.size(), num_handlers);

  for (int i = 0; i < num_handlers; i++) {
    EXPECT_EQ(results[i], i);
  }
}

TEST(IoContextTests, PollWithWorkGuard) {
  constexpr int num_handlers = 5;

  std::array<Handler, num_handlers> handlers;
  std::vector<int> results;

  IoContext context;
  WorkGuard guard(context);

  for (int i = 0; i < num_handlers; i++) {
    handlers[i] = [i, &results]() -> void {
        results.push_back(i);
    };
  }

  for (int i = 0; i < num_handlers; i++) {
    context.Post(std::move(handlers[i]));
  }
  EXPECT_EQ(context.Poll(), num_handlers);

  EXPECT_EQ(results.size(), num_handlers);

  for (int i = 0; i < num_handlers; i++) {
    EXPECT_EQ(results[i], i);
  }
}

TEST(IoContextTests, WorkGuard) {
  IoContext context;

  WorkGuard guard0(context);
  EXPECT_EQ(context.GetOutstandingWorkCount(), 1);

  WorkGuard extra_guard(context);
  EXPECT_EQ(context.GetOutstandingWorkCount(), 2);

  WorkGuard guard1(std::move(guard0));
  EXPECT_EQ(context.GetOutstandingWorkCount(), 2);

  WorkGuard guard2(context);
  EXPECT_EQ(context.GetOutstandingWorkCount(), 3);

  guard2 = std::move(guard1);
  EXPECT_EQ(context.GetOutstandingWorkCount(), 2);

  extra_guard.Reset();
  EXPECT_EQ(context.GetOutstandingWorkCount(), 1);

  guard1.Reset();
  EXPECT_EQ(context.GetOutstandingWorkCount(), 1);

  guard0.Reset();
  EXPECT_EQ(context.GetOutstandingWorkCount(), 1);

  guard2.Reset();
  EXPECT_EQ(context.GetOutstandingWorkCount(), 0);
}
