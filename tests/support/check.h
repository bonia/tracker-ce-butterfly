// Smallest possible test framework: TEST("name") { CHECK(...); CHECK_EQ(actual, expected); }
#pragma once

#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace check
{
struct Test
{
    const char* name;
    void (*run)();
};

inline std::vector<Test>& tests()
{
    static std::vector<Test> list;
    return list;
}

inline int failures = 0;

struct Register
{
    Register(const char* name, void (*run)()) { tests().push_back({ name, run }); }
};

template <typename T>
std::string text(const T& value)
{
    std::ostringstream out;
    if constexpr (sizeof(T) == 1)
        out << static_cast<int>(value);
    else
        out << value;
    return out.str();
}
inline std::string text(const std::string& value) { return "\"" + value + "\""; }

inline void fail(const char* file, int line, const std::string& message)
{
    ++failures;
    printf("    %s:%d: %s\n", file, line, message.c_str());
}
} // namespace check

#define CHECK_JOIN2(a, b) a##b
#define CHECK_JOIN(a, b) CHECK_JOIN2(a, b)

#define TEST(name)                                                                                 \
    static void CHECK_JOIN(test_, __LINE__)();                                                     \
    static check::Register CHECK_JOIN(register_, __LINE__)(name, CHECK_JOIN(test_, __LINE__));     \
    static void CHECK_JOIN(test_, __LINE__)()

#define CHECK(condition)                                                                           \
    do                                                                                             \
    {                                                                                              \
        if (!(condition))                                                                          \
            check::fail(__FILE__, __LINE__, #condition);                                           \
    } while (0)

#define CHECK_EQ(actual, expected)                                                                 \
    do                                                                                             \
    {                                                                                              \
        const auto checkActual = (actual);                                                         \
        const auto checkExpected = (expected);                                                     \
        if (!(checkActual == checkExpected))                                                       \
            check::fail(__FILE__,                                                                  \
                        __LINE__,                                                                  \
                        std::string(#actual) + " is " + check::text(checkActual) +                 \
                          ", expected " + check::text(checkExpected));                             \
    } while (0)

#define CHECK_STR(actual, expected) CHECK_EQ(std::string(actual), std::string(expected))

int main()
{
    int failedTests = 0;
    for (const auto& test : check::tests())
    {
        const int before = check::failures;
        test.run();
        const bool ok = check::failures == before;
        failedTests += ok ? 0 : 1;
        printf("  %s %s\n", ok ? "ok  " : "FAIL", test.name);
    }
    printf("  %zu tests, %d failed\n", check::tests().size(), failedTests);
    return failedTests == 0 ? 0 : 1;
}

// A failed assert of the firmware ends the test
void assert_func_play(const char* file, int line)
{
    printf("    %s:%d: assert failed\n", file, line);
    fflush(stdout);
    __builtin_trap();
}
