#include "net/io_context.h"

#include <mutex>
#include <utility>

namespace torrential {
namespace net {

IoContext::WorkGuard::WorkGuard(IoContext& context) : context_(&context) {
  std::scoped_lock lock(context_->mutex_);
  context_->outstanding_work_++;
}

IoContext::WorkGuard::WorkGuard(IoContext::WorkGuard&& old_guard) noexcept
  : context_(std::exchange(old_guard.context_, nullptr)) {
  // Reset() is not necessary as this is a newly constructed one.
}

IoContext::WorkGuard& IoContext::WorkGuard::operator=(
    IoContext::WorkGuard&& old_guard) noexcept {
  if (this == &old_guard) { return *this; }
  Reset();
  context_ = std::exchange(old_guard.context_, nullptr);
  return *this;
}

void IoContext::WorkGuard::Reset() {
  if (!context_) {
    return;
  }
  IoContext* context = std::exchange(context_, nullptr);
  std::scoped_lock lock(context->mutex_);
  if (--context->outstanding_work_ == 0) {
    context->cv_.notify_all();
  }
}

IoContext::WorkGuard::~WorkGuard() {
  Reset();
}

void IoContext::Post(Handler handler) {
  if (!handler) { return; }
  std::scoped_lock lock(mutex_);
  handlers_.push_back(std::move(handler));
  cv_.notify_one();
}

std::size_t IoContext::Run() {
  std::size_t completed_handlers = 0;

  while (true) {
    std::unique_lock lock(mutex_);
    cv_.wait(lock, [this]() -> bool {
        return !handlers_.empty() || outstanding_work_ == 0 || stopped_;
    });
    if (stopped_) { break; }
    if (handlers_.empty()) { break; }
    Handler handler = std::move(handlers_.front());
    handlers_.pop_front();
    lock.unlock();
    handler();
    completed_handlers++;
  }

  return completed_handlers;
}

std::size_t IoContext::Poll() {
  std::size_t completed_handlers = 0;

  while (true) {
    Handler handler;
    {
      std::scoped_lock lock(mutex_);
      if (stopped_ || handlers_.empty()) {
          break;
      }
      handler = std::move(handlers_.front());
      handlers_.pop_front();
    }
    handler();
    completed_handlers++;
  }

  return completed_handlers;
}

void IoContext::Stop() {
  std::scoped_lock lock(mutex_);
  stopped_ = true;
  cv_.notify_all();
}

bool IoContext::Stopped() const {
  std::scoped_lock lock(mutex_);
  return stopped_;
}

void IoContext::Restart() {
  std::scoped_lock lock(mutex_);
  stopped_ = false;
}

std::size_t IoContext::GetOutstandingWorkCount() const {
  std::scoped_lock lock(mutex_);
  return outstanding_work_;
}

std::size_t IoContext::GetReadyHandlerCount() const {
  std::scoped_lock lock(mutex_);
  return handlers_.size();
}

}  // namespace net
}  // namespace torrential
