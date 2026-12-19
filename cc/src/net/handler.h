#ifndef TORRENTIAL_CC_SRC_NET_HANDLER_H_
#define TORRENTIAL_CC_SRC_NET_HANDLER_H_

#include <functional>

namespace torrential {
namespace net {

using Handler = std::move_only_function<void()>;

}  // namespace net
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_NET_HANDLER_H_
