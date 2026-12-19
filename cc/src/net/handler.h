#ifndef TORRENTIAL_CC_SRC_NET_HANDLER_H_
#define TORRENTIAL_CC_SRC_NET_HANDLER_H_

#include <functional>

#include "result/result.h"

namespace torrential {
namespace net {

using Handler = std::move_only_function<void()>;
using WaitHandler = std::move_only_function<void(result::Status)>;

}  // namespace net
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_NET_HANDLER_H_
