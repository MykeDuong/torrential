#ifndef TORRENTIAL_CC_SRC_RESULT_MACROS_H_
#define TORRENTIAL_CC_SRC_RESULT_MACROS_H_

#include <expected>
#include <optional>
#include <system_error>
#include <type_traits>
#include <utility>

#define TORRENTIAL_INTERNAL_EXTRACT(...) TORRENTIAL_INTERNAL_EXTRACT __VA_ARGS__
#define TORRENTIAL_INTERNAL_NOTHING_TORRENTIAL_INTERNAL_EXTRACT
#define TORRENTIAL_INTERNAL_PASTE(x, ...) x##__VA_ARGS__
#define TORRENTIAL_INTERNAL_EVALUATING_PASTE(x, ...) \
  TORRENTIAL_INTERNAL_PASTE(x, __VA_ARGS__)
#define TORRENTIAL_INTERNAL_UNPAREN(x) \
  TORRENTIAL_INTERNAL_EVALUATING_PASTE( \
      TORRENTIAL_INTERNAL_NOTHING_, TORRENTIAL_INTERNAL_EXTRACT x)

#define TORRENTIAL_INTERNAL_CONCAT_IMPL(x, y) x##y
#define TORRENTIAL_INTERNAL_CONCAT(x, y) TORRENTIAL_INTERNAL_CONCAT_IMPL(x, y)

#define TORRENTIAL_INTERNAL_ASSIGN_OR_RETURN_IMPL(tmp, lhs, ...) \
  auto tmp{__VA_ARGS__}; \
  if (!tmp.has_value()) { \
    return ::std::unexpected(::std::move(tmp).error()); \
  } \
  TORRENTIAL_INTERNAL_UNPAREN(lhs) = *::std::move(tmp)

// ASSIGN_OR_RETURN doesn't work with lhs as ternary (cond ? a : b) 
// or non-full parentheses, e.g. (*pp)->mem
// Not supported to be used multiple times in the same line
#define TORRENTIAL_ASSIGN_OR_RETURN(lhs, ...) \
  TORRENTIAL_INTERNAL_ASSIGN_OR_RETURN_IMPL( \
    TORRENTIAL_INTERNAL_CONCAT(torrential_assign_or_return_result, __LINE__), \
    lhs, \
    __VA_ARGS__ \
  )

#define TORRENTIAL_RETURN_IF_ERROR(...) \
  do { \
    auto torrential_return_if_error_result{__VA_ARGS__}; \
    static_assert( \
        ::std::is_same_v<decltype(torrential_return_if_error_result), \
                                  ::std::expected<void, ::std::error_code>>, \
        "TORRENTIAL_RETURN_IF_ERROR " \
        "requires std::expected<void, std::error_code"); \
    if (!torrential_return_if_error_result.has_value()) { \
      return ::std::unexpected( \
          ::std::move(torrential_return_if_error_result).error()); \
    } \
  } while (false)

#endif  // TORRENTIAL_CC_SRC_RESULT_MACROS_H_
