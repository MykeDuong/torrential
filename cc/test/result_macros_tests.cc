#include "result/macros.h"

#include <cerrno>
#include <expected>
#include <memory>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "result/result.h"

namespace {

using ::torrential::result::Result;
using ::torrential::result::Status;

std::error_code MakeErr(int err = EINVAL) {
  return std::error_code(err, std::generic_category());
}

Result<int> CreateInt(int value = 1) { return value; }

Result<int> FailInt(int err = EINVAL) { return std::unexpected(MakeErr(err)); }

Result<std::pair<int, int>> CreateIntPair() { return std::make_pair(10, 20); }

Status OkStatus() { return {}; }

Status FailStatus(int err = EACCES) { return std::unexpected(MakeErr(err)); }

template <typename A, typename B>
Result<std::pair<A, B>> MakeTemplatePair(A a, B b) {
  return std::pair<A, B>{std::move(a), std::move(b)};
}

template <typename A, typename B>
Status MakeTemplateStatus(bool ok, int err = EIO) {
  if (ok) {
    return {};
  }
  return std::unexpected(MakeErr(err));
}

struct CopyMoveCounts {
  int copies = 0;
  int moves = 0;
};

struct TrackedValue {
  explicit TrackedValue(int v, CopyMoveCounts* c) : value(v), counts(c) {}
  TrackedValue(const TrackedValue& other)
      : value(other.value), counts(other.counts) {
    if (counts) {
      counts->copies++;
    }
  }
  TrackedValue& operator=(const TrackedValue& other) {
    if (this != &other) {
      value = other.value;
      counts = other.counts;
      if (counts) {
        counts->copies++;
      }
    }
    return *this;
  }
  TrackedValue(TrackedValue&& other) noexcept
      : value(other.value), counts(other.counts) {
    other.value = -1;
    if (counts) {
      counts->moves++;
    }
  }
  TrackedValue& operator=(TrackedValue&& other) noexcept {
    if (this != &other) {
      value = other.value;
      counts = other.counts;
      other.value = -1;
      if (counts) {
        counts->moves++;
      }
    }
    return *this;
  }

  int value = 0;
  CopyMoveCounts* counts = nullptr;
};

struct NoDefaultMoveOnly {
  explicit NoDefaultMoveOnly(int v) : value(v) {}
  NoDefaultMoveOnly(const NoDefaultMoveOnly&) = delete;
  NoDefaultMoveOnly& operator=(const NoDefaultMoveOnly&) = delete;
  NoDefaultMoveOnly(NoDefaultMoveOnly&& other) noexcept
      : value(std::exchange(other.value, -1)) {}
  NoDefaultMoveOnly& operator=(NoDefaultMoveOnly&& other) noexcept {
    if (this != &other) {
      value = std::exchange(other.value, -1);
    }
    return *this;
  }

  int value;
};

struct Immovable {
  explicit Immovable(int v) : value(v) {}
  Immovable(const Immovable&) = delete;
  Immovable& operator=(const Immovable&) = delete;
  Immovable(Immovable&&) = delete;
  Immovable& operator=(Immovable&&) = delete;

  int value;
};

struct SmallError {
  int code;
};

struct WideError {
  int code;
  WideError(SmallError e) : code(e.code * 10) {}
};

struct WrappedErrorCode {
  std::error_code ec;
  WrappedErrorCode(std::error_code e) : ec(e) {}
};

class CustomErrorCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "custom"; }
  std::string message(int ev) const override {
    return "custom:" + std::to_string(ev);
  }
};

const std::error_category& GetCustomCategory() {
  static const CustomErrorCategory category;
  return category;
}

[[nodiscard]] Status NodiscardOk() { return {}; }
[[nodiscard]] Status NodiscardFail(int err) { return FailStatus(err); }
[[nodiscard]] Result<int> NodiscardInt(int v) { return v; }

// ============================================================================
// TORRENTIAL_ASSIGN_OR_RETURN — Correctness
// ============================================================================

TEST(ResultMacrosTests, HandleIntResult) {
  auto fn = []() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(int a, CreateInt());
    TORRENTIAL_ASSIGN_OR_RETURN(const int b, CreateInt(2));
    TORRENTIAL_ASSIGN_OR_RETURN(auto c, CreateInt(3));
    return a + b + c;
  };
  Result<int> res = fn();
  ASSERT_TRUE(res.has_value());
  EXPECT_EQ(*res, 6);
}

TEST(ResultMacrosTests, HandleIntPairAndTupleResult) {
  auto pair_fn = []() -> Result<std::pair<int, int>> {
    TORRENTIAL_ASSIGN_OR_RETURN((std::pair<int, int> a), CreateIntPair());
    return a;
  };
  Result<std::pair<int, int>> pair = pair_fn();
  ASSERT_TRUE(pair.has_value());
  EXPECT_EQ(pair->first, 10);
  EXPECT_EQ(pair->second, 20);

  auto tuple_fn = []() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(
        (std::tuple<int, int, int> t),
        Result<std::tuple<int, int, int>>{std::make_tuple(1, 2, 3)});
    return std::get<0>(t) + std::get<1>(t) + std::get<2>(t);
  };
  Result<int> sum = tuple_fn();
  ASSERT_TRUE(sum.has_value());
  EXPECT_EQ(*sum, 6);
}

TEST(ResultMacrosTests, AssignOrReturnStructuredBindingsAndTie) {
  auto binding_fn = []() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN((auto [a, b]), CreateIntPair());
    return a + b;
  };
  ASSERT_EQ(binding_fn(), 30);

  auto tie_fn = []() -> Result<int> {
    int x = 0;
    int y = 0;
    TORRENTIAL_ASSIGN_OR_RETURN(std::tie(x, y), CreateIntPair());
    return x * y;
  };
  ASSERT_EQ(tie_fn(), 200);
}

TEST(ResultMacrosTests, AssignOrReturnExistingLvalues) {
  struct Box {
    int member = 0;
  };

  auto fn = []() -> Result<int> {
    int existing = 5;
    TORRENTIAL_ASSIGN_OR_RETURN(existing, CreateInt(existing + 1));

    Box box;
    TORRENTIAL_ASSIGN_OR_RETURN(box.member, CreateInt(10));

    int target = 0;
    int* ptr = &target;
    TORRENTIAL_ASSIGN_OR_RETURN(*ptr, CreateInt(20));

    int arr[2] = {0, 0};
    TORRENTIAL_ASSIGN_OR_RETURN(arr[1], CreateInt(30));

    return existing + box.member + target + arr[1];
  };
  ASSERT_EQ(fn(), 66);
}

TEST(ResultMacrosTests, AssignOrReturnPropagatesErrorAndDoesNotMutateTarget) {
  bool reached_after_error = false;
  int existing = 99;

  auto fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(existing, FailInt(ENOENT));
    reached_after_error = true;
    return existing;
  };

  Result<int> res = fn();
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error(), MakeErr(ENOENT));
  EXPECT_FALSE(reached_after_error);
  EXPECT_EQ(existing, 99);
}

TEST(ResultMacrosTests, AssignOrReturnCrossReturnTypesAndErrorConversion) {
  auto to_string_fn = []() -> Result<std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(int v, FailInt(EPERM));
    return std::to_string(v);
  };
  Result<std::string> str_res = to_string_fn();
  ASSERT_FALSE(str_res.has_value());
  EXPECT_EQ(str_res.error(), MakeErr(EPERM));

  auto to_status_fn = []() -> Status {
    TORRENTIAL_ASSIGN_OR_RETURN([[maybe_unused]] int v, FailInt(EBADF));
    return {};
  };
  Status status_res = to_status_fn();
  ASSERT_FALSE(status_res.has_value());
  EXPECT_EQ(status_res.error(), MakeErr(EBADF));

  auto convert_err_fn = []() -> std::expected<int, WideError> {
    auto inner = []() -> std::expected<int, SmallError> {
      return std::unexpected(SmallError{7});
    };
    TORRENTIAL_ASSIGN_OR_RETURN(int v, inner());
    return v;
  };
  std::expected<int, WideError> wide_res = convert_err_fn();
  ASSERT_FALSE(wide_res.has_value());
  EXPECT_EQ(wide_res.error().code, 70);
}

TEST(ResultMacrosTests, AssignOrReturnFalsySuccessValues) {
  auto bool_fn = []() -> Result<bool> {
    TORRENTIAL_ASSIGN_OR_RETURN(bool b, Result<bool>{false});
    return b;
  };
  Result<bool> bool_res = bool_fn();
  ASSERT_TRUE(bool_res.has_value());
  EXPECT_FALSE(*bool_res);

  auto zero_fn = []() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(int z, Result<int>{0});
    return z;
  };
  ASSERT_EQ(zero_fn(), 0);

  auto ptr_fn = []() -> Result<int*> {
    TORRENTIAL_ASSIGN_OR_RETURN(int* p, Result<int*>{nullptr});
    return p;
  };
  Result<int*> ptr_res = ptr_fn();
  ASSERT_TRUE(ptr_res.has_value());
  EXPECT_EQ(*ptr_res, nullptr);
}

TEST(ResultMacrosTests, AssignOrReturnRhsWithCommas) {
  auto fn = []() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(auto p1, MakeTemplatePair<int, int>(3, 4));
    TORRENTIAL_ASSIGN_OR_RETURN(
        auto p2, (Result<std::pair<int, int>>{std::pair<int, int>{5, 6}}));
    return p1.first + p1.second + p2.first + p2.second;
  };
  ASSERT_EQ(fn(), 18);
}

TEST(ResultMacrosTests, AssignOrReturnNestedLambda) {
  auto outer = []() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(int a, CreateInt(10));
    auto inner = [a]() -> Result<int> {
      TORRENTIAL_ASSIGN_OR_RETURN(int b, CreateInt(5));
      return a + b;
    };
    TORRENTIAL_ASSIGN_OR_RETURN(int c, inner());
    return c;
  };
  ASSERT_EQ(outer(), 15);
}

// ============================================================================
// TORRENTIAL_ASSIGN_OR_RETURN — Safety, Lifetimes & Value Semantics
// ============================================================================

TEST(ResultMacrosTests, AssignOrReturnEvaluatesRhsExactlyOnce) {
  int ok_calls = 0;
  auto ok_fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(int v, [&]() -> Result<int> {
      ok_calls++;
      return 42;
    }());
    return v;
  };
  ASSERT_EQ(ok_fn(), 42);
  EXPECT_EQ(ok_calls, 1);

  int err_calls = 0;
  auto err_fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(int v, [&]() -> Result<int> {
      err_calls++;
      return FailInt(EAGAIN);
    }());
    return v;
  };
  Result<int> err_res = err_fn();
  ASSERT_FALSE(err_res.has_value());
  EXPECT_EQ(err_calls, 1);
}

TEST(ResultMacrosTests, AssignOrReturnMoveOnlyAndNonDefaultConstructible) {
  auto unique_ptr_fn = []() -> Result<int> {
    auto make_ptr = []() -> Result<std::unique_ptr<int>> {
      return std::make_unique<int>(77);
    };
    TORRENTIAL_ASSIGN_OR_RETURN(auto p1, make_ptr());

    Result<std::unique_ptr<int>> existing = std::make_unique<int>(23);
    TORRENTIAL_ASSIGN_OR_RETURN(auto p2, std::move(existing));
    return *p1 + *p2;
  };
  ASSERT_EQ(unique_ptr_fn(), 100);

  auto no_default_fn = []() -> Result<int> {
    auto make_val = []() -> Result<NoDefaultMoveOnly> {
      return NoDefaultMoveOnly(55);
    };
    TORRENTIAL_ASSIGN_OR_RETURN(NoDefaultMoveOnly x, make_val());
    return x.value;
  };
  ASSERT_EQ(no_default_fn(), 55);
}

TEST(ResultMacrosTests, AssignOrReturnZeroCopiesOnRvalueAndPreservesLvalue) {
  CopyMoveCounts prvalue_counts;
  auto prvalue_fn = [&]() -> Result<int> {
    auto make_tracked = [&]() -> Result<TrackedValue> {
      return Result<TrackedValue>(std::in_place, 12, &prvalue_counts);
    };
    TORRENTIAL_ASSIGN_OR_RETURN(TrackedValue v, make_tracked());
    return v.value;
  };
  ASSERT_EQ(prvalue_fn(), 12);
  EXPECT_EQ(prvalue_counts.copies, 0);
  EXPECT_EQ(prvalue_counts.moves, 1);

  CopyMoveCounts rvalue_counts;
  Result<TrackedValue> rvalue_src(std::in_place, 34, &rvalue_counts);
  auto rvalue_fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(TrackedValue v, std::move(rvalue_src));
    return v.value;
  };
  ASSERT_EQ(rvalue_fn(), 34);
  EXPECT_EQ(rvalue_counts.copies, 0);

  // Passing an lvalue must not steal/move from the caller's Result.
  Result<std::string> lvalue_src = std::string("keep-me-intact-long-string");
  auto lvalue_fn = [&]() -> Result<std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(std::string s, lvalue_src);
    return s;
  };
  Result<std::string> copied = lvalue_fn();
  ASSERT_TRUE(copied.has_value());
  EXPECT_EQ(*copied, "keep-me-intact-long-string");
  ASSERT_TRUE(lvalue_src.has_value());
  EXPECT_EQ(*lvalue_src, "keep-me-intact-long-string");
}

TEST(ResultMacrosTests, AssignOrReturnImmovableByReference) {
  auto make_immovable = []() -> Result<Immovable> {
    return Result<Immovable>(std::in_place, 88);
  };
  auto fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(const auto& imm, make_immovable());
    return imm.value;
  };
  ASSERT_EQ(fn(), 88);
}

TEST(ResultMacrosTests, AssignOrReturnTemporaryMemberRefDoesNotDangle) {
  struct Owner {
    Result<std::string> data =
        std::string("heap-allocated-string-to-catch-asan-uaf");
    const Result<std::string>& GetRef() const { return data; }
  };
  auto make_owner = []() -> Owner { return Owner{}; };

  auto fn = [&]() -> Result<std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(std::string s, make_owner().GetRef());
    return s;
  };
  Result<std::string> res = fn();
  ASSERT_TRUE(res.has_value());
  EXPECT_EQ(*res, "heap-allocated-string-to-catch-asan-uaf");
}

TEST(ResultMacrosTests, AssignOrReturnMoveOnlyErrorType) {
  using MoveErrResult = std::expected<int, std::unique_ptr<int>>;
  auto make_err = []() -> MoveErrResult {
    return std::unexpected(std::make_unique<int>(404));
  };
  auto fn = [&]() -> MoveErrResult {
    TORRENTIAL_ASSIGN_OR_RETURN(int v, make_err());
    return v;
  };
  MoveErrResult res = fn();
  ASSERT_FALSE(res.has_value());
  ASSERT_NE(res.error(), nullptr);
  EXPECT_EQ(*res.error(), 404);
}

TEST(ResultMacrosTests, AssignOrReturnWorksInConstexpr) {
  constexpr auto fn = [](bool fail) -> std::expected<int, int> {
    auto step = [fail]() -> std::expected<int, int> {
      if (fail) {
        return std::unexpected(7);
      }
      return 15;
    };
    TORRENTIAL_ASSIGN_OR_RETURN(int v, step());
    return v * 2;
  };
  static_assert(fn(false).has_value() && *fn(false) == 30);
  static_assert(!fn(true).has_value() && fn(true).error() == 7);
  EXPECT_EQ(*fn(false), 30);
  EXPECT_EQ(fn(true).error(), 7);
}

TEST(ResultMacrosTests, AssignOrReturnLhsEvaluationCountAndShortCircuit) {
  int lhs_evals = 0;
  int slot = 99;
  auto get_slot = [&]() -> int& {
    lhs_evals++;
    return slot;
  };

  auto err_fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(get_slot(), FailInt(ENOENT));
    return slot;
  };
  Result<int> err_res = err_fn();
  ASSERT_FALSE(err_res.has_value());
  EXPECT_EQ(err_res.error(), MakeErr(ENOENT));
  EXPECT_EQ(lhs_evals, 0);
  EXPECT_EQ(slot, 99);

  auto ok_fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(get_slot(), CreateInt(42));
    return slot;
  };
  ASSERT_EQ(ok_fn(), 42);
  EXPECT_EQ(lhs_evals, 1);
  EXPECT_EQ(slot, 42);
}

TEST(ResultMacrosTests, AssignOrReturnComplexAndDoubleParenthesizedLhs) {
  // Single-parenthesized expressions like (cond ? a : b) or (*pp)->member
  // have their leading parentheses stripped by UNPAREN; double parentheses
  // preserve expression grouping safely.
  auto ternary_fn = [](bool pick_first) -> Result<std::pair<int, int>> {
    int a = 0;
    int b = 0;
    TORRENTIAL_ASSIGN_OR_RETURN(((pick_first ? a : b)), CreateInt(7));
    return std::make_pair(a, b);
  };
  ASSERT_EQ(ternary_fn(/*pick_first=*/true), std::make_pair(7, 0));
  ASSERT_EQ(ternary_fn(/*pick_first=*/false), std::make_pair(0, 7));

  struct Holder {
    int member = 0;
  };
  auto deref_arrow_fn = []() -> Result<int> {
    Holder h;
    Holder* p = &h;
    Holder** pp = &p;
    TORRENTIAL_ASSIGN_OR_RETURN(((*pp)->member), CreateInt(19));
    return h.member;
  };
  ASSERT_EQ(deref_arrow_fn(), 19);

  auto refs_and_bindings_fn = []() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN((const auto& [first, second]), CreateIntPair());
    TORRENTIAL_ASSIGN_OR_RETURN(
        ([[maybe_unused]] ::std::pair<int, int> unused_pair), CreateIntPair());
    TORRENTIAL_ASSIGN_OR_RETURN(auto&& rref_str, []() -> Result<std::string> {
      return std::string("heap-allocated-string-bound-by-rvalue-ref");
    }());
    EXPECT_EQ(rref_str, "heap-allocated-string-bound-by-rvalue-ref");
    return first + second;
  };
  ASSERT_EQ(refs_and_bindings_fn(), 30);

  // Declaring a variable that shadows an outer variable can safely read the
  // outer variable in the RHS because the temporary is evaluated first.
  auto shadow_fn = []() -> Result<int> {
    int x = 10;
    {
      TORRENTIAL_ASSIGN_OR_RETURN(int x, CreateInt(x + 5));
      EXPECT_EQ(x, 15);
    }
    return x;
  };
  ASSERT_EQ(shadow_fn(), 10);
}

TEST(ResultMacrosTests, AssignOrReturnErrorPathsForMoveOnlyImmovableAndLvalues) {
  // Error path for non-default-constructible move-only type.
  auto no_default_err = []() -> Result<int> {
    auto fail_val = []() -> Result<NoDefaultMoveOnly> {
      return std::unexpected(MakeErr(EBUSY));
    };
    TORRENTIAL_ASSIGN_OR_RETURN(NoDefaultMoveOnly x, fail_val());
    return x.value;
  };
  Result<int> nd_res = no_default_err();
  ASSERT_FALSE(nd_res.has_value());
  EXPECT_EQ(nd_res.error(), MakeErr(EBUSY));

  // Error path for immovable type bound by const reference.
  auto immovable_err = []() -> Result<int> {
    auto fail_imm = []() -> Result<Immovable> {
      return std::unexpected(MakeErr(ENOMEM));
    };
    TORRENTIAL_ASSIGN_OR_RETURN(const auto& imm, fail_imm());
    return imm.value;
  };
  Result<int> imm_res = immovable_err();
  ASSERT_FALSE(imm_res.has_value());
  EXPECT_EQ(imm_res.error(), MakeErr(ENOMEM));

  // Const lvalue Result works in both success and error states.
  const Result<std::string> const_ok =
      std::string("const-lvalue-success-string-preserved");
  auto from_const_ok = [&]() -> Result<std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(std::string s, const_ok);
    return s;
  };
  ASSERT_EQ(from_const_ok(), "const-lvalue-success-string-preserved");
  EXPECT_EQ(*const_ok, "const-lvalue-success-string-preserved");

  // Non-const lvalue Result in error state must not be stolen/moved-from.
  std::expected<int, std::string> lvalue_err =
      std::unexpected(std::string("lvalue-error-message-must-not-be-stolen"));
  auto from_lvalue_err = [&]() -> std::expected<int, std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(int v, lvalue_err);
    return v;
  };
  auto err_out = from_lvalue_err();
  ASSERT_FALSE(err_out.has_value());
  EXPECT_EQ(err_out.error(), "lvalue-error-message-must-not-be-stolen");
  EXPECT_EQ(lvalue_err.error(), "lvalue-error-message-must-not-be-stolen");

  // Rvalue error propagation performs zero copies.
  CopyMoveCounts err_counts;
  auto from_rvalue_err = [&]() -> std::expected<int, TrackedValue> {
    auto make_err = [&]() -> std::expected<int, TrackedValue> {
      return std::unexpected(TrackedValue(11, &err_counts));
    };
    TORRENTIAL_ASSIGN_OR_RETURN(int v, make_err());
    return v;
  };
  auto tracked_err = from_rvalue_err();
  ASSERT_FALSE(tracked_err.has_value());
  EXPECT_EQ(tracked_err.error().value, 11);
  EXPECT_EQ(err_counts.copies, 0);
}

TEST(ResultMacrosTests, AssignOrReturnInsideLoopDestroysTempEachIteration) {
  struct LiveTracked {
    explicit LiveTracked(int v, int* live_counter)
        : value(v), live(live_counter) {
      (*live)++;
    }
    LiveTracked(const LiveTracked&) = delete;
    LiveTracked& operator=(const LiveTracked&) = delete;
    LiveTracked(LiveTracked&& other) noexcept
        : value(other.value), live(std::exchange(other.live, nullptr)) {}
    LiveTracked& operator=(LiveTracked&&) = delete;
    ~LiveTracked() {
      if (live) {
        (*live)--;
      }
    }

    int value;
    int* live;
  };

  int live_count = 0;
  auto fn = [&]() -> Result<int> {
    int sum = 0;
    for (int i = 1; i <= 5; ++i) {
      auto make_item = [&]() -> Result<LiveTracked> {
        return Result<LiveTracked>(std::in_place, i, &live_count);
      };
      TORRENTIAL_ASSIGN_OR_RETURN(LiveTracked item, make_item());
      // Only `item` owns the live resource (moved out of the hidden temp),
      // and prior iterations' temps have already been destroyed.
      EXPECT_EQ(live_count, 1);
      sum += item.value;
    }
    EXPECT_EQ(live_count, 0);
    return sum;
  };
  ASSERT_EQ(fn(), 15);
  EXPECT_EQ(live_count, 0);
}

TEST(ResultMacrosTests, AssignOrReturnNestedExpectedUnwrapsOnlyOuterLayer) {
  auto outer_ok_inner_ok = []() -> Result<int> {
    auto make_nested = []() -> Result<Result<int>> { return Result<int>{42}; };
    TORRENTIAL_ASSIGN_OR_RETURN(Result<int> inner, make_nested());
    if (!inner.has_value()) {
      return std::unexpected(MakeErr(EFAULT));
    }
    return *inner;
  };
  ASSERT_EQ(outer_ok_inner_ok(), 42);

  // Outer succeeds while holding an inner error: macro must unwrap the outer
  // Result and NOT short-circuit on the inner error.
  bool reached_after_unwrap = false;
  auto outer_ok_inner_err = [&]() -> Result<int> {
    auto make_nested = []() -> Result<Result<int>> {
      return Result<int>{std::unexpected(MakeErr(ENOENT))};
    };
    TORRENTIAL_ASSIGN_OR_RETURN(Result<int> inner, make_nested());
    reached_after_unwrap = true;
    EXPECT_FALSE(inner.has_value());
    EXPECT_EQ(inner.error(), MakeErr(ENOENT));
    return 7;
  };
  ASSERT_EQ(outer_ok_inner_err(), 7);
  EXPECT_TRUE(reached_after_unwrap);

  auto outer_err = []() -> Result<int> {
    auto make_nested = []() -> Result<Result<int>> {
      return std::unexpected(MakeErr(EACCES));
    };
    TORRENTIAL_ASSIGN_OR_RETURN(Result<int> inner, make_nested());
    return inner.value_or(0);
  };
  Result<int> res = outer_err();
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error(), MakeErr(EACCES));
}

TEST(ResultMacrosTests, AssignOrReturnImplicitValueConversions) {
  struct Base {
    virtual ~Base() = default;
    virtual int Id() const = 0;
  };
  struct Derived : Base {
    int Id() const override { return 99; }
  };

  auto fn = []() -> Result<std::pair<std::string, int>> {
    auto make_cstr = []() -> Result<const char*> { return "converted"; };
    TORRENTIAL_ASSIGN_OR_RETURN(std::string s, make_cstr());

    auto make_derived = []() -> Result<std::unique_ptr<Derived>> {
      return std::make_unique<Derived>();
    };
    TORRENTIAL_ASSIGN_OR_RETURN(std::unique_ptr<Base> base, make_derived());
    return std::make_pair(std::move(s), base->Id());
  };

  auto res = fn();
  ASSERT_TRUE(res.has_value());
  EXPECT_EQ(res->first, "converted");
  EXPECT_EQ(res->second, 99);
}

TEST(ResultMacrosTests, AssignOrReturnBitfieldAndProxyLvalues) {
  struct BitBox {
    unsigned bits : 3 = 1;
  };

  BitBox box;
  std::vector<bool> flags = {false, false, false};

  auto ok_fn = [&]() -> Status {
    TORRENTIAL_ASSIGN_OR_RETURN(box.bits, Result<unsigned>{5});
    TORRENTIAL_ASSIGN_OR_RETURN(flags[1], Result<bool>{true});
    return {};
  };
  ASSERT_TRUE(ok_fn().has_value());
  EXPECT_EQ(box.bits, 5u);
  EXPECT_FALSE(flags[0]);
  EXPECT_TRUE(flags[1]);
  EXPECT_FALSE(flags[2]);

  auto err_fn = [&]() -> Status {
    TORRENTIAL_ASSIGN_OR_RETURN(box.bits,
                                Result<unsigned>{std::unexpected(MakeErr(EIO))});
    TORRENTIAL_ASSIGN_OR_RETURN(flags[0], Result<bool>{true});
    return {};
  };
  Status err_res = err_fn();
  ASSERT_FALSE(err_res.has_value());
  EXPECT_EQ(err_res.error(), MakeErr(EIO));
  EXPECT_EQ(box.bits, 5u);
  EXPECT_FALSE(flags[0]);
}

TEST(ResultMacrosTests,
     AssignOrReturnConstRvalueAndAutoRrefLvalueDoesNotMutateSource) {
  auto make_const_ok = []() -> const Result<std::string> {
    return std::string("const-rvalue-heap-string-payload");
  };
  auto make_const_err = []() -> const Result<std::string> {
    return std::unexpected(MakeErr(EPERM));
  };

  auto ok_fn = [&]() -> Result<std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(std::string s, make_const_ok());
    return s;
  };
  ASSERT_EQ(ok_fn(), "const-rvalue-heap-string-payload");

  auto err_fn = [&]() -> Result<std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(std::string s, make_const_err());
    return s;
  };
  Result<std::string> err_res = err_fn();
  ASSERT_FALSE(err_res.has_value());
  EXPECT_EQ(err_res.error(), MakeErr(EPERM));

  // Because the macro materializes a local copy `auto tmp{rhs}`, binding
  // `auto&&` to an lvalue Result mutates only the hidden copy, not `src`.
  Result<std::string> src = std::string("original-lvalue-heap-string");
  auto rref_fn = [&]() -> Result<std::string> {
    TORRENTIAL_ASSIGN_OR_RETURN(auto&& s, src);
    s = "mutated-local-copy-only";
    return s;
  };
  ASSERT_EQ(rref_fn(), "mutated-local-copy-only");
  ASSERT_TRUE(src.has_value());
  EXPECT_EQ(*src, "original-lvalue-heap-string");
}

TEST(ResultMacrosTests,
     AssignOrReturnRefBindingOutlivesLaterDestructorsInSameScope) {
  std::string observed_in_dtor;
  struct DtorReader {
    const std::string& ref;
    std::string* out;
    ~DtorReader() { *out = ref; }
  };

  auto fn = [&]() -> Status {
    TORRENTIAL_ASSIGN_OR_RETURN(const auto& s, []() -> Result<std::string> {
      return std::string("heap-allocated-string-verified-in-dtor");
    }());
    DtorReader reader{s, &observed_in_dtor};
    return {};
  };
  ASSERT_TRUE(fn().has_value());
  EXPECT_EQ(observed_in_dtor, "heap-allocated-string-verified-in-dtor");
}

TEST(ResultMacrosTests, AssignOrReturnFalsyErrorCodeStillPropagates) {
  // Default-constructed std::error_code{} converts to false, yet an unexpected
  // Result holding it must still be treated as an error.
  bool reached = false;
  auto fn = [&]() -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(
        int v, Result<int>{std::unexpected(std::error_code{})});
    reached = true;
    return v;
  };
  Result<int> res = fn();
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error(), std::error_code{});
  EXPECT_FALSE(reached);
}

TEST(ResultMacrosTests, AssignOrReturnParenthesizedCommaRhsAndSwitchBraces) {
  int side_effects = 0;
  auto fn = [&](int mode) -> Result<int> {
    switch (mode) {
      case 0: {
        TORRENTIAL_ASSIGN_OR_RETURN(int v, (side_effects++, CreateInt(11)));
        return v;
      }
      case 1: {
        TORRENTIAL_ASSIGN_OR_RETURN(int v, (side_effects++, FailInt(EAGAIN)));
        return v;
      }
      default:
        return 0;
    }
  };

  ASSERT_EQ(fn(0), 11);
  EXPECT_EQ(side_effects, 1);

  Result<int> err = fn(1);
  ASSERT_FALSE(err.has_value());
  EXPECT_EQ(err.error(), MakeErr(EAGAIN));
  EXPECT_EQ(side_effects, 2);
}

// ============================================================================
// TORRENTIAL_RETURN_IF_ERROR — Correctness & Safety
// ============================================================================

TEST(ResultMacrosTests, ReturnIfErrorSucceedsAndContinues) {
  auto fn = []() -> Result<int> {
    TORRENTIAL_RETURN_IF_ERROR(OkStatus());

    Status ok_lvalue;
    TORRENTIAL_RETURN_IF_ERROR(ok_lvalue);

    const Status ok_const;
    TORRENTIAL_RETURN_IF_ERROR(ok_const);

    Status ok_xvalue;
    TORRENTIAL_RETURN_IF_ERROR(std::move(ok_xvalue));

    return 123;
  };
  ASSERT_EQ(fn(), 123);
}

TEST(ResultMacrosTests, ReturnIfErrorPropagatesAndShortCircuits) {
  bool reached = false;
  auto status_fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(FailStatus(EPIPE));
    reached = true;
    return {};
  };
  Status s = status_fn();
  ASSERT_FALSE(s.has_value());
  EXPECT_EQ(s.error(), MakeErr(EPIPE));
  EXPECT_FALSE(reached);

  auto result_fn = [&]() -> Result<int> {
    TORRENTIAL_RETURN_IF_ERROR(FailStatus(ETIMEDOUT));
    reached = true;
    return 1;
  };
  Result<int> r = result_fn();
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error(), MakeErr(ETIMEDOUT));
  EXPECT_FALSE(reached);

  auto convert_err_fn = []() -> std::expected<void, WrappedErrorCode> {
    TORRENTIAL_RETURN_IF_ERROR(FailStatus(EACCES));
    return {};
  };
  std::expected<void, WrappedErrorCode> conv = convert_err_fn();
  ASSERT_FALSE(conv.has_value());
  EXPECT_EQ(conv.error().ec, MakeErr(EACCES));
}

TEST(ResultMacrosTests, ReturnIfErrorValueCategoriesAndPreservation) {
  // Non-const lvalue error is copied without corrupting the caller's Status.
  Status lvalue_err = FailStatus(EACCES);
  auto from_lvalue = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(lvalue_err);
    return {};
  };
  Status lvalue_out = from_lvalue();
  ASSERT_FALSE(lvalue_out.has_value());
  EXPECT_EQ(lvalue_out.error(), MakeErr(EACCES));
  ASSERT_FALSE(lvalue_err.has_value());
  EXPECT_EQ(lvalue_err.error(), MakeErr(EACCES));

  // Const lvalue error is copied and preserved.
  const Status const_err = FailStatus(EPERM);
  auto from_const = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(const_err);
    return {};
  };
  Status const_out = from_const();
  ASSERT_FALSE(const_out.has_value());
  EXPECT_EQ(const_out.error(), MakeErr(EPERM));
  ASSERT_FALSE(const_err.has_value());
  EXPECT_EQ(const_err.error(), MakeErr(EPERM));

  // Xvalue error propagates cleanly.
  Status xvalue_err = FailStatus(EAGAIN);
  auto from_xvalue = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(std::move(xvalue_err));
    return {};
  };
  Status xvalue_out = from_xvalue();
  ASSERT_FALSE(xvalue_out.has_value());
  EXPECT_EQ(xvalue_out.error(), MakeErr(EAGAIN));

  // Non-const Status& returned by a function is evaluated once and preserved.
  int ref_calls = 0;
  Status stored_err = FailStatus(ENODEV);
  auto get_status_ref = [&]() -> Status& {
    ref_calls++;
    return stored_err;
  };
  auto from_ref_fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(get_status_ref());
    return {};
  };
  Status ref_out = from_ref_fn();
  ASSERT_FALSE(ref_out.has_value());
  EXPECT_EQ(ref_out.error(), MakeErr(ENODEV));
  EXPECT_EQ(ref_calls, 1);
  ASSERT_FALSE(stored_err.has_value());
  EXPECT_EQ(stored_err.error(), MakeErr(ENODEV));
}

TEST(ResultMacrosTests, ReturnIfErrorEvaluatesExpressionExactlyOnce) {
  int ok_calls = 0;
  auto ok_fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR([&]() -> Status {
      ok_calls++;
      return {};
    }());
    return {};
  };
  ASSERT_TRUE(ok_fn().has_value());
  EXPECT_EQ(ok_calls, 1);

  int err_calls = 0;
  auto err_fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR([&]() -> Status {
      err_calls++;
      return FailStatus(EIO);
    }());
    return {};
  };
  ASSERT_FALSE(err_fn().has_value());
  EXPECT_EQ(err_calls, 1);
}

TEST(ResultMacrosTests, ReturnIfErrorSafeInUnbracedIfElse) {
  auto fn = [](bool check_error, bool should_fail) -> Result<int> {
    if (check_error)
      TORRENTIAL_RETURN_IF_ERROR(should_fail ? FailStatus(EINVAL) : OkStatus());
    else
      return 2;
    return 1;
  };

  ASSERT_EQ(fn(/*check_error=*/true, /*should_fail=*/false), 1);
  ASSERT_EQ(fn(/*check_error=*/false, /*should_fail=*/true), 2);
  Result<int> failed = fn(/*check_error=*/true, /*should_fail=*/true);
  ASSERT_FALSE(failed.has_value());
  EXPECT_EQ(failed.error(), MakeErr(EINVAL));
}

TEST(ResultMacrosTests, ReturnIfErrorTemplateCommasAndSameLineCalls) {
  auto fn = []() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(MakeTemplateStatus<int, int>(true)); TORRENTIAL_RETURN_IF_ERROR(MakeTemplateStatus<int, int>(false, EAGAIN));
    return {};
  };
  Status res = fn();
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error(), MakeErr(EAGAIN));
}

TEST(ResultMacrosTests, ReturnIfErrorTemporaryMemberRefDoesNotDangle) {
  struct StatusOwner {
    std::unique_ptr<Status> status =
        std::make_unique<Status>(FailStatus(ECONNRESET));
    const Status& GetRef() const { return *status; }
  };
  auto make_owner = []() -> StatusOwner { return StatusOwner{}; };

  auto fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(make_owner().GetRef());
    return {};
  };
  Status res = fn();
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error(), MakeErr(ECONNRESET));
}

TEST(ResultMacrosTests, ReturnIfErrorWorksInConstexpr) {
  constexpr auto fn = [](bool fail) -> Result<int> {
    auto check = [fail]() -> Status {
      if (fail) {
        return std::unexpected(MakeErr(EINVAL));
      }
      return {};
    };
    TORRENTIAL_RETURN_IF_ERROR(check());
    return 42;
  };
  // std::error_code constructors are non-constexpr in C++23, so only the
  // success path can be evaluated in a constant expression.
  static_assert(fn(false).has_value() && *fn(false) == 42);
  EXPECT_EQ(*fn(false), 42);
  Result<int> err = fn(true);
  ASSERT_FALSE(err.has_value());
  EXPECT_EQ(err.error(), MakeErr(EINVAL));
}

TEST(ResultMacrosTests, ReturnIfErrorNestedLambdaAndUnbracedLoops) {
  auto nested_ok = []() -> Status {
    TORRENTIAL_RETURN_IF_ERROR([]() -> Status {
      TORRENTIAL_RETURN_IF_ERROR(OkStatus());
      return {};
    }());
    return {};
  };
  EXPECT_TRUE(nested_ok().has_value());

  auto nested_err = []() -> Status {
    TORRENTIAL_RETURN_IF_ERROR([]() -> Status {
      TORRENTIAL_RETURN_IF_ERROR(FailStatus(ENETDOWN));
      return {};
    }());
    return {};
  };
  Status nested_res = nested_err();
  ASSERT_FALSE(nested_res.has_value());
  EXPECT_EQ(nested_res.error(), MakeErr(ENETDOWN));

  // Unbraced for/while statements bind cleanly via do { ... } while (false).
  auto loop_fn = [](int fail_at) -> Result<int> {
    int completed = 0;
    for (int i = 0; i < 4; ++i)
      TORRENTIAL_RETURN_IF_ERROR(i == fail_at ? FailStatus(EAGAIN) : OkStatus());
    int n = 0;
    while (n < 3)
      TORRENTIAL_RETURN_IF_ERROR(++n == fail_at - 10 ? FailStatus(EIO)
                                                     : OkStatus());
    completed = n;
    return completed;
  };
  ASSERT_EQ(loop_fn(/*fail_at=*/99), 3);
  Result<int> for_fail = loop_fn(/*fail_at=*/2);
  ASSERT_FALSE(for_fail.has_value());
  EXPECT_EQ(for_fail.error(), MakeErr(EAGAIN));
  Result<int> while_fail = loop_fn(/*fail_at=*/12);
  ASSERT_FALSE(while_fail.has_value());
  EXPECT_EQ(while_fail.error(), MakeErr(EIO));
}

TEST(ResultMacrosTests, ReturnIfErrorConstRvalueFalsyErrorCodeAndSwitchCase) {
  auto make_const_ok = []() -> const Status { return {}; };
  auto make_const_err = []() -> const Status {
    return std::unexpected(MakeErr(EPROTO));
  };

  auto const_ok_fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(make_const_ok());
    return {};
  };
  EXPECT_TRUE(const_ok_fn().has_value());

  auto const_err_fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(make_const_err());
    return {};
  };
  Status const_err_res = const_err_fn();
  ASSERT_FALSE(const_err_res.has_value());
  EXPECT_EQ(const_err_res.error(), MakeErr(EPROTO));

  // Default-constructed std::error_code{} is falsy, yet must still propagate.
  bool reached = false;
  auto falsy_ec_fn = [&]() -> Status {
    TORRENTIAL_RETURN_IF_ERROR(Status{std::unexpected(std::error_code{})});
    reached = true;
    return {};
  };
  Status falsy_res = falsy_ec_fn();
  ASSERT_FALSE(falsy_res.has_value());
  EXPECT_EQ(falsy_res.error(), std::error_code{});
  EXPECT_FALSE(reached);

  // Safe directly inside unbraced switch cases and with parenthesized comma
  // expressions.
  int side_effects = 0;
  auto switch_fn = [&](int mode) -> Result<int> {
    switch (mode) {
      case 0:
        TORRENTIAL_RETURN_IF_ERROR((side_effects++, OkStatus()));
        return 10;
      case 1:
        TORRENTIAL_RETURN_IF_ERROR((side_effects++, FailStatus(EBADF)));
        return 20;
      default:
        return 0;
    }
  };
  ASSERT_EQ(switch_fn(0), 10);
  EXPECT_EQ(side_effects, 1);
  Result<int> switch_err = switch_fn(1);
  ASSERT_FALSE(switch_err.has_value());
  EXPECT_EQ(switch_err.error(), MakeErr(EBADF));
  EXPECT_EQ(side_effects, 2);
}

TEST(ResultMacrosTests, MixedMacrosInSameFunction) {
  auto pipeline = [](int fail_step) -> Result<int> {
    TORRENTIAL_RETURN_IF_ERROR(fail_step == 1 ? FailStatus(EINVAL)
                                              : OkStatus());
    TORRENTIAL_ASSIGN_OR_RETURN(
        int a, fail_step == 2 ? FailInt(ENOENT) : CreateInt(10));
    TORRENTIAL_RETURN_IF_ERROR(fail_step == 3 ? FailStatus(EPIPE) : OkStatus());
    TORRENTIAL_ASSIGN_OR_RETURN(
        int b, fail_step == 4 ? FailInt(EIO) : CreateInt(a * 2));
    return a + b;
  };

  ASSERT_EQ(pipeline(/*fail_step=*/0), 30);

  Result<int> r1 = pipeline(1);
  ASSERT_FALSE(r1.has_value());
  EXPECT_EQ(r1.error(), MakeErr(EINVAL));

  Result<int> r2 = pipeline(2);
  ASSERT_FALSE(r2.has_value());
  EXPECT_EQ(r2.error(), MakeErr(ENOENT));

  Result<int> r3 = pipeline(3);
  ASSERT_FALSE(r3.has_value());
  EXPECT_EQ(r3.error(), MakeErr(EPIPE));

  Result<int> r4 = pipeline(4);
  ASSERT_FALSE(r4.has_value());
  EXPECT_EQ(r4.error(), MakeErr(EIO));
}

TEST(ResultMacrosTests, AssignOrReturnMoveAssignToExistingTarget) {
  auto ptr = std::make_unique<int>(10);
  auto ok_fn = [&]() -> Status {
    auto make_ptr = []() -> Result<std::unique_ptr<int>> {
      return std::make_unique<int>(25);
    };
    TORRENTIAL_ASSIGN_OR_RETURN(ptr, make_ptr());
    return {};
  };
  ASSERT_TRUE(ok_fn().has_value());
  ASSERT_NE(ptr, nullptr);
  EXPECT_EQ(*ptr, 25);

  // Error path must not reset or overwrite an existing move-only target.
  auto err_fn = [&]() -> Status {
    auto fail_ptr = []() -> Result<std::unique_ptr<int>> {
      return std::unexpected(MakeErr(ENOMEM));
    };
    TORRENTIAL_ASSIGN_OR_RETURN(ptr, fail_ptr());
    return {};
  };
  Status err_res = err_fn();
  ASSERT_FALSE(err_res.has_value());
  EXPECT_EQ(err_res.error(), MakeErr(ENOMEM));
  ASSERT_NE(ptr, nullptr);
  EXPECT_EQ(*ptr, 25);

  // Move-assigning into an existing TrackedValue performs zero copies on
  // prvalue RHS.
  CopyMoveCounts counts;
  TrackedValue existing(1, &counts);
  auto assign_tracked = [&]() -> Status {
    auto make_tracked = [&]() -> Result<TrackedValue> {
      return Result<TrackedValue>(std::in_place, 42, &counts);
    };
    TORRENTIAL_ASSIGN_OR_RETURN(existing, make_tracked());
    return {};
  };
  ASSERT_TRUE(assign_tracked().has_value());
  EXPECT_EQ(existing.value, 42);
  EXPECT_EQ(counts.copies, 0);
  EXPECT_EQ(counts.moves, 1);
}

TEST(ResultMacrosTests, AssignOrReturnInlineNestedLambdaInRhs) {
  auto outer = [](bool fail_inner) -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN(int a, [&]() -> Result<int> {
      TORRENTIAL_ASSIGN_OR_RETURN(
          int b, fail_inner ? FailInt(EPIPE) : CreateInt(7));
      return b * 3;
    }());
    return a + 1;
  };

  ASSERT_EQ(outer(/*fail_inner=*/false), 22);
  Result<int> err = outer(/*fail_inner=*/true);
  ASSERT_FALSE(err.has_value());
  EXPECT_EQ(err.error(), MakeErr(EPIPE));
}

TEST(ResultMacrosTests, MacrosWorkInDependentTemplateAndClassMethods) {
  auto templated = []<typename T>(Result<T> input, bool fail_status)
      -> Result<T> {
    TORRENTIAL_RETURN_IF_ERROR(fail_status ? FailStatus(EAGAIN) : OkStatus());
    TORRENTIAL_ASSIGN_OR_RETURN(T value, std::move(input));
    return value;
  };
  ASSERT_EQ(templated(Result<int>{9}, /*fail_status=*/false), 9);
  ASSERT_EQ(templated(Result<std::string>{"ok"}, /*fail_status=*/false), "ok");
  Result<int> t_err = templated(Result<int>{9}, /*fail_status=*/true);
  ASSERT_FALSE(t_err.has_value());
  EXPECT_EQ(t_err.error(), MakeErr(EAGAIN));

  struct Accumulator {
    Status Load(bool fail_second) {
      TORRENTIAL_ASSIGN_OR_RETURN(first_, CreateInt(11));
      TORRENTIAL_ASSIGN_OR_RETURN(
          this->second_, fail_second ? FailInt(EIO) : CreateInt(22));
      return {};
    }

    int first_ = 0;
    int second_ = 0;
  };

  Accumulator acc;
  ASSERT_TRUE(acc.Load(/*fail_second=*/false).has_value());
  EXPECT_EQ(acc.first_, 11);
  EXPECT_EQ(acc.second_, 22);

  Accumulator acc_fail;
  Status fail = acc_fail.Load(/*fail_second=*/true);
  ASSERT_FALSE(fail.has_value());
  EXPECT_EQ(fail.error(), MakeErr(EIO));
  EXPECT_EQ(acc_fail.first_, 11);
  EXPECT_EQ(acc_fail.second_, 0);
}

TEST(ResultMacrosTests, AssignOrReturnMultiArgAndParenthesizedCommaLhs) {
  struct PairTable {
    int cells[2][2] = {{0, 0}, {0, 0}};
    int& At(int r, int c) { return cells[r][c]; }
    int& operator[](std::pair<int, int> key) {
      return cells[key.first][key.second];
    }
  };

  PairTable table;
  auto fn = [&]() -> Status {
    TORRENTIAL_ASSIGN_OR_RETURN(table.At(0, 1), CreateInt(13));
    TORRENTIAL_ASSIGN_OR_RETURN((table[std::pair<int, int>{1, 0}]),
                                CreateInt(29));
    return {};
  };
  ASSERT_TRUE(fn().has_value());
  EXPECT_EQ(table.cells[0][1], 13);
  EXPECT_EQ(table.cells[1][0], 29);
}

TEST(ResultMacrosTests, LegacyCopyOnlyValueAndReturnIfErrorToNonVoidConverted) {
  // Type with user-declared copy constructor (no move constructor declared):
  // *std::move(tmp) cleanly falls back to copy construction.
  struct CopyOnly {
    explicit CopyOnly(int v) : value(v) {}
    CopyOnly(const CopyOnly& other) : value(other.value) {}
    CopyOnly& operator=(const CopyOnly& other) {
      value = other.value;
      return *this;
    }
    int value;
  };

  auto copy_only_fn = []() -> Result<int> {
    auto make_copy_only = []() -> Result<CopyOnly> { return CopyOnly(37); };
    TORRENTIAL_ASSIGN_OR_RETURN(CopyOnly c, make_copy_only());
    return c.value;
  };
  ASSERT_EQ(copy_only_fn(), 37);

  // TORRENTIAL_RETURN_IF_ERROR converting std::error_code -> WrappedErrorCode
  // inside a function returning a non-void expected.
  auto cross_fn = []() -> std::expected<int, WrappedErrorCode> {
    TORRENTIAL_RETURN_IF_ERROR(FailStatus(EHOSTUNREACH));
    return 1;
  };
  std::expected<int, WrappedErrorCode> res = cross_fn();
  ASSERT_FALSE(res.has_value());
  EXPECT_EQ(res.error().ec, MakeErr(EHOSTUNREACH));
}

TEST(ResultMacrosTests, AssignOrReturnStructuredBindingWithMoveOnlyTypes) {
  using PtrPair = std::pair<std::unique_ptr<int>, std::unique_ptr<int>>;
  auto make_pair = [](bool fail) -> Result<PtrPair> {
    if (fail) {
      return std::unexpected(MakeErr(ENOMEM));
    }
    return PtrPair{std::make_unique<int>(13), std::make_unique<int>(29)};
  };

  auto fn = [&](bool fail) -> Result<int> {
    TORRENTIAL_ASSIGN_OR_RETURN((auto [first, second]), make_pair(fail));
    return *first + *second;
  };

  ASSERT_EQ(fn(/*fail=*/false), 42);
  Result<int> err = fn(/*fail=*/true);
  ASSERT_FALSE(err.has_value());
  EXPECT_EQ(err.error(), MakeErr(ENOMEM));
}

TEST(ResultMacrosTests,
     AssignOrReturnUnparenthesizedMultiCommaRhsAndLhsForms) {
  auto fn = [](bool take_branch) -> Result<int> {
    // Unparenthesized RHS with multiple commas inside template/brace init.
    TORRENTIAL_ASSIGN_OR_RETURN(
        auto p, Result<std::pair<int, int>>{std::pair<int, int>{5, 6}});

    int existing = 0;
    TORRENTIAL_ASSIGN_OR_RETURN((existing), CreateInt(10));
    TORRENTIAL_ASSIGN_OR_RETURN(decltype(existing) extra, CreateInt(4));

    int branch_val = 0;
    if (take_branch) {
      TORRENTIAL_ASSIGN_OR_RETURN(branch_val, CreateInt(7));
    } else {
      TORRENTIAL_ASSIGN_OR_RETURN(branch_val, FailInt(EIO));
    }
    return p.first + p.second + existing + extra + branch_val;
  };

  ASSERT_EQ(fn(/*take_branch=*/true), 32);
  Result<int> err = fn(/*take_branch=*/false);
  ASSERT_FALSE(err.has_value());
  EXPECT_EQ(err.error(), MakeErr(EIO));
}

TEST(ResultMacrosTests, ReturnIfErrorCustomCategoryNodiscardAndControlFlow) {
  // Preserves non-generic std::error_category identity and value.
  auto custom_cat_fn = []() -> Status {
    std::error_code custom_ec(42, GetCustomCategory());
    TORRENTIAL_RETURN_IF_ERROR(Status{std::unexpected(custom_ec)});
    return {};
  };
  Status custom_res = custom_cat_fn();
  ASSERT_FALSE(custom_res.has_value());
  EXPECT_EQ(custom_res.error().value(), 42);
  EXPECT_EQ(&custom_res.error().category(), &GetCustomCategory());

  auto system_cat_fn = []() -> Status {
    std::error_code sys_ec(EACCES, std::system_category());
    TORRENTIAL_RETURN_IF_ERROR(Status{std::unexpected(sys_ec)});
    return {};
  };
  Status sys_res = system_cat_fn();
  ASSERT_FALSE(sys_res.has_value());
  EXPECT_EQ(sys_res.error().value(), EACCES);
  EXPECT_EQ(&sys_res.error().category(), &std::system_category());

  // Compatible with [[nodiscard]] functions under -Werror.
  auto nodiscard_fn = [](bool fail) -> Result<int> {
    TORRENTIAL_RETURN_IF_ERROR(NodiscardOk());
    TORRENTIAL_ASSIGN_OR_RETURN(int v, NodiscardInt(17));
    if (fail) {
      TORRENTIAL_RETURN_IF_ERROR(NodiscardFail(EPIPE));
    }
    return v;
  };
  ASSERT_EQ(nodiscard_fn(/*fail=*/false), 17);
  Result<int> nd_err = nodiscard_fn(/*fail=*/true);
  ASSERT_FALSE(nd_err.has_value());
  EXPECT_EQ(nd_err.error(), MakeErr(EPIPE));

  // Safe inside unbraced if / else-if / else chains and do-while loops.
  auto flow_fn = [](int mode) -> Result<int> {
    if (mode == 0)
      TORRENTIAL_RETURN_IF_ERROR(FailStatus(EINVAL));
    else if (mode == 1)
      TORRENTIAL_RETURN_IF_ERROR(OkStatus());
    else
      TORRENTIAL_RETURN_IF_ERROR(FailStatus(ENOENT));

    int count = 0;
    do {
      TORRENTIAL_RETURN_IF_ERROR(
          mode == 1 && count == 2 ? FailStatus(EAGAIN) : OkStatus());
      count++;
    } while (count < 4);
    return count;
  };
  Result<int> r0 = flow_fn(0);
  ASSERT_FALSE(r0.has_value());
  EXPECT_EQ(r0.error(), MakeErr(EINVAL));

  Result<int> r1 = flow_fn(1);
  ASSERT_FALSE(r1.has_value());
  EXPECT_EQ(r1.error(), MakeErr(EAGAIN));

  Result<int> r2 = flow_fn(2);
  ASSERT_FALSE(r2.has_value());
  EXPECT_EQ(r2.error(), MakeErr(ENOENT));
}

}  // namespace
