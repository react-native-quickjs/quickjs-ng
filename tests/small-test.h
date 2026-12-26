/*
 * The few macros of GoogleTest that the C++ tests of this repository use, so that nothing is downloaded for them. One test program is one file: it
 * includes this header and ends up with a main() that runs every TEST and TEST_F, or those whose name contains the first argument.
 */
#ifndef SMALL_TEST_H
#define SMALL_TEST_H

#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace testing {

class Test {
 public:
  virtual ~Test() = default;
  virtual void SetUp() {}
  virtual void TearDown() {}
  virtual void TestBody() = 0;
};

struct Case {
  std::string name;
  Test *(*make)();
};
inline std::vector<Case> &cases() {
  static std::vector<Case> all;
  return all;
}
inline int &failures() {
  static int n;
  return n;
}
inline bool add(const char *name, Test *(*make)()) {
  cases().push_back({name, make});
  return true;
}

/* How a value looks in the message of a failure. */
template <typename T, typename = void>
struct Shown {
  static std::string of(const T &) { return "(a value)"; }
};
template <typename T>
struct Shown<T, std::void_t<decltype(std::declval<std::ostream &>() << std::declval<const T &>())>> {
  static std::string of(const T &v) {
    std::ostringstream s;
    s << v;
    return s.str();
  }
};
template <>
struct Shown<std::nullptr_t> {
  static std::string of(std::nullptr_t) { return "nullptr"; }
};

/* One failed check. What is streamed into it is part of the message; it is counted and printed when the statement ends. */
class Failure {
 public:
  Failure(const char *file, int line, const std::string &what) { text_ << file << ":" << line << ": " << what; }
  ~Failure() {
    std::fprintf(stderr, "  %s\n", text_.str().c_str());
    failures()++;
  }
  template <typename T>
  Failure &operator<<(const T &v) {
    text_ << (first_ ? ": " : "") << v;
    first_ = false;
    return *this;
  }

 private:
  std::ostringstream text_;
  bool first_ = true;
};
struct Return {
  void operator=(const Failure &) const {}
};

template <typename A, typename B>
std::string sides(const char *a, const char *op, const char *b, const A &x, const B &y) {
  return std::string(a) + " " + op + " " + b + " (" + Shown<A>::of(x) + " and " + Shown<B>::of(y) + ")";
}

inline int run(int argc, char **argv) {
  int n = 0, bad = 0;
  for (const Case &c : cases()) {
    if (argc > 1 && c.name.find(argv[1]) == std::string::npos) continue;
    const int before = failures();
    std::fprintf(stderr, "%s\n", c.name.c_str());
    Test *t = c.make();
    t->SetUp();
    t->TestBody();
    t->TearDown();
    delete t;
    n++;
    if (failures() != before) {
      bad++;
      std::fprintf(stderr, "FAIL %s\n", c.name.c_str());
    }
  }
  std::printf("%d tests, %d failed\n", n, bad);
  return bad != 0 || n == 0;
}

}  // namespace testing

#define SMALL_TEST_(base, suite, name)                                                            \
  class suite##_##name##_Test : public base {                                                     \
   public:                                                                                        \
    void TestBody() override;                                                                     \
  };                                                                                              \
  static const bool suite##_##name##_added =                                                      \
      ::testing::add(#suite "." #name, []() -> ::testing::Test * { return new suite##_##name##_Test; }); \
  void suite##_##name##_Test::TestBody()
#define TEST(suite, name) SMALL_TEST_(::testing::Test, suite, name)
#define TEST_F(suite, name) SMALL_TEST_(suite, suite, name)

/* `ok` is computed in a lambda, so that each operand is evaluated once. */
#define SMALL_CHECK_(how, a, op, b)                                                                              \
  if (const std::string bad_ = [&]() -> std::string {                                                             \
        const auto &x_ = (a);                                                                                     \
        const auto &y_ = (b);                                                                                     \
        return (x_ op y_) ? std::string() : ::testing::sides(#a, #op, #b, x_, y_);                                 \
      }();                                                                                                        \
      bad_.empty()) {                                                                                             \
  } else                                                                                                          \
    how ::testing::Failure(__FILE__, __LINE__, "expected " + bad_)
#define SMALL_BOOL_(how, a, want)                                                                                 \
  if (static_cast<bool>(a) == want) {                                                                             \
  } else                                                                                                          \
    how ::testing::Failure(__FILE__, __LINE__, "expected " #a " to be " #want)
#define SMALL_GO_ON_
#define SMALL_RETURN_ return ::testing::Return() =

#define EXPECT_EQ(a, b) SMALL_CHECK_(SMALL_GO_ON_, a, ==, b)
#define EXPECT_NE(a, b) SMALL_CHECK_(SMALL_GO_ON_, a, !=, b)
#define EXPECT_GT(a, b) SMALL_CHECK_(SMALL_GO_ON_, a, >, b)
#define EXPECT_GE(a, b) SMALL_CHECK_(SMALL_GO_ON_, a, >=, b)
#define EXPECT_LT(a, b) SMALL_CHECK_(SMALL_GO_ON_, a, <, b)
#define EXPECT_LE(a, b) SMALL_CHECK_(SMALL_GO_ON_, a, <=, b)
#define EXPECT_TRUE(a) SMALL_BOOL_(SMALL_GO_ON_, a, true)
#define EXPECT_FALSE(a) SMALL_BOOL_(SMALL_GO_ON_, a, false)
#define ASSERT_EQ(a, b) SMALL_CHECK_(SMALL_RETURN_, a, ==, b)
#define ASSERT_NE(a, b) SMALL_CHECK_(SMALL_RETURN_, a, !=, b)
#define ASSERT_GT(a, b) SMALL_CHECK_(SMALL_RETURN_, a, >, b)
#define ASSERT_GE(a, b) SMALL_CHECK_(SMALL_RETURN_, a, >=, b)
#define ASSERT_TRUE(a) SMALL_BOOL_(SMALL_RETURN_, a, true)
#define ASSERT_FALSE(a) SMALL_BOOL_(SMALL_RETURN_, a, false)
#define ADD_FAILURE() ::testing::Failure(__FILE__, __LINE__, "failed")
#define SUCCEED() static_cast<void>(0)

int main(int argc, char **argv) { return ::testing::run(argc, argv); }

#endif /* SMALL_TEST_H */
