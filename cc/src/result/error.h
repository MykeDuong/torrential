#ifndef TORRENTIAL_CC_SRC_RESULT_ERROR_H_
#define TORRENTIAL_CC_SRC_RESULT_ERROR_H_

#include <cerrno>
#include <expected>
#include <system_error>

namespace torrential {
namespace result {

inline std::unexpected<std::error_code> CreateErrnoError(int err = errno) {
  return std::unexpected(std::error_code(err, std::generic_category()));
}

}  // namespace result
}  // namespace torrential

#endif  // TORRENTIAL_CC_SRC_RESULT_ERROR_H_
