#pragma once

// The test framework. TEST_CASE registers a function; CHECK records a failure
// and continues; REQUIRE records a failure and ends the case. Test programs
// link rwsim_test_main, which runs every case whose name contains one of the
// command-line arguments (all cases without arguments; --list prints names).

#include <cmath>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace rwsim::test {

using CaseFn = void (*)();

struct Registrar {
  Registrar(const char* name, const char* file, int line, CaseFn fn);
};

// Records a failure of the running case and prints it.
void fail(const char* file, int line, const std::string& message);

// Thrown by REQUIRE to leave the running case.
struct RequireFailed {};

// The repository root; tests also run with it as the working directory.
const std::string& source_dir();
std::string source_path(std::string_view relative);

template <class T>
std::string show(const T& value) {
  if constexpr (std::is_same_v<T, bool>) {
    return value ? "true" : "false";
  } else if constexpr (std::is_floating_point_v<T>) {
    std::ostringstream os;
    os.precision(std::numeric_limits<T>::max_digits10);
    os << value;
    return os.str();
  } else if constexpr (std::is_same_v<T, char> || std::is_same_v<T, signed char> || std::is_same_v<T, unsigned char>) {
    return std::to_string(static_cast<int>(value));
  } else if constexpr (std::is_enum_v<T>) {
    return std::to_string(static_cast<long long>(static_cast<std::underlying_type_t<T>>(value)));
  } else if constexpr (std::is_convertible_v<const T&, std::string_view>) {
    return "\"" + std::string(std::string_view(value)) + "\"";
  } else if constexpr (requires(std::ostream& os, const T& v) { os << v; }) {
    std::ostringstream os;
    os << value;
    return os.str();
  } else {
    return "(unprintable)";
  }
}

// Integers of different signedness compare by value, not by conversion.
template <class A, class B>
bool equal(const A& a, const B& b) {
  if constexpr (std::is_integral_v<A> && std::is_integral_v<B> && !std::is_same_v<A, bool> && !std::is_same_v<B, bool>) {
    return std::cmp_equal(a, b);
  } else {
    return a == b;
  }
}

}  // namespace rwsim::test

#define RWSIM_TEST_JOIN2(a, b) a##b
#define RWSIM_TEST_JOIN(a, b) RWSIM_TEST_JOIN2(a, b)
#define RWSIM_TEST_CASE_IMPL(name, fn)                                                                  \
  static void fn();                                                                                     \
  static const ::rwsim::test::Registrar RWSIM_TEST_JOIN(fn, _registrar){name, __FILE__, __LINE__, &fn}; \
  static void fn()
#define TEST_CASE(name) RWSIM_TEST_CASE_IMPL(name, RWSIM_TEST_JOIN(rwsim_test_case_, __COUNTER__))

#define CHECK(expr)                                                                        \
  do {                                                                                     \
    if (!(expr)) ::rwsim::test::fail(__FILE__, __LINE__, "CHECK(" #expr ") is false"); \
  } while (0)

#define REQUIRE(expr)                                                                   \
  do {                                                                                  \
    if (!(expr)) {                                                                      \
      ::rwsim::test::fail(__FILE__, __LINE__, "REQUIRE(" #expr ") is false");          \
      throw ::rwsim::test::RequireFailed{};                                             \
    }                                                                                   \
  } while (0)

#define CHECK_EQ(a, b)                                                                                  \
  do {                                                                                                  \
    const auto& rwsim_check_a = (a);                                                                    \
    const auto& rwsim_check_b = (b);                                                                    \
    if (!::rwsim::test::equal(rwsim_check_a, rwsim_check_b)) {                                          \
      ::rwsim::test::fail(__FILE__, __LINE__,                                                           \
                          "CHECK_EQ(" #a ", " #b "): " + ::rwsim::test::show(rwsim_check_a) + " != " + \
                              ::rwsim::test::show(rwsim_check_b));                                      \
    }                                                                                                   \
  } while (0)

#define CHECK_NEAR(a, b, tolerance)                                                                          \
  do {                                                                                                       \
    const double rwsim_check_a = static_cast<double>(a);                                                     \
    const double rwsim_check_b = static_cast<double>(b);                                                     \
    if (!(std::fabs(rwsim_check_a - rwsim_check_b) <= static_cast<double>(tolerance))) {                     \
      ::rwsim::test::fail(__FILE__, __LINE__,                                                                \
                          "CHECK_NEAR(" #a ", " #b ", " #tolerance "): " + ::rwsim::test::show(rwsim_check_a) + \
                              " vs " + ::rwsim::test::show(rwsim_check_b));                                  \
    }                                                                                                        \
  } while (0)

#define CHECK_THROWS(expr)                                                                           \
  do {                                                                                               \
    bool rwsim_threw = false;                                                                        \
    try {                                                                                            \
      static_cast<void>(expr);                                                                       \
    } catch (...) {                                                                                  \
      rwsim_threw = true;                                                                            \
    }                                                                                                \
    if (!rwsim_threw) ::rwsim::test::fail(__FILE__, __LINE__, "CHECK_THROWS(" #expr "): no exception"); \
  } while (0)

#define CHECK_THROWS_AS(expr, type)                                                                         \
  do {                                                                                                      \
    bool rwsim_threw = false;                                                                               \
    try {                                                                                                   \
      static_cast<void>(expr);                                                                              \
    } catch (const type&) {                                                                                 \
      rwsim_threw = true;                                                                                   \
    } catch (...) {                                                                                         \
    }                                                                                                       \
    if (!rwsim_threw) ::rwsim::test::fail(__FILE__, __LINE__, "CHECK_THROWS_AS(" #expr ", " #type ") failed"); \
  } while (0)
