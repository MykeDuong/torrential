#ifndef TORRENTIAL_CC_SRC_RESULT_RESULT_H_
#define TORRENTIAL_CC_SRC_RESULT_RESULT_H_

#include <expected>
#include <system_error>

namespace torrential {
namespace result {

template <typename T> using Result = std::expected<T, std::error_code>;
using Status = Result<void>;

inline constexpr Status OkStatus() noexcept { return {}; }

}  // namespace result
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_RESULT_RESULT_H_
