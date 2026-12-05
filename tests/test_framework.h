#ifndef RPA_TEST_FRAMEWORK_H
#define RPA_TEST_FRAMEWORK_H

/*
 * test_framework.h — 零第三方依賴極簡測試斷言巨集
 */

#include <cstdio>
#include <cstdlib>

namespace rpa_test {

inline int& FailureCount() {
    static int count = 0;
    return count;
}

inline int& CheckCount() {
    static int count = 0;
    return count;
}

} /* namespace rpa_test */

#define RPA_TEST_CASE(name) static void test_##name()

#define RPA_RUN_TEST(name)                                                       \
    do {                                                                         \
        int before_fail = rpa_test::FailureCount();                              \
        std::printf("[RUN ] %s\n", #name);                                       \
        std::fflush(stdout);                                                     \
        test_##name();                                                           \
        if (rpa_test::FailureCount() == before_fail) {                           \
            std::printf("[PASS] %s\n", #name);                                   \
        } else {                                                                 \
            std::printf("[FAIL] %s\n", #name);                                   \
        }                                                                        \
        std::fflush(stdout);                                                     \
    } while (0)

#define RPA_EXPECT_TRUE(cond)                                                    \
    do {                                                                         \
        ++rpa_test::CheckCount();                                                \
        if (!(cond)) {                                                           \
            ++rpa_test::FailureCount();                                          \
            std::fprintf(stderr, "  斷言失敗 (%s:%d): %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

#define RPA_EXPECT_EQ(a, b)                                                      \
    do {                                                                         \
        ++rpa_test::CheckCount();                                                \
        if (!((a) == (b))) {                                                     \
            ++rpa_test::FailureCount();                                          \
            std::fprintf(stderr, "  相等斷言失敗 (%s:%d): %s == %s\n", __FILE__, __LINE__, #a, #b); \
        }                                                                        \
    } while (0)

#define RPA_TEST_SUMMARY()                                                       \
    do {                                                                         \
        std::printf("測試總計：檢查 %d 項，失敗 %d 項\n",                        \
            rpa_test::CheckCount(), rpa_test::FailureCount());                   \
        return (rpa_test::FailureCount() == 0) ? 0 : 1;                          \
    } while (0)

#endif /* RPA_TEST_FRAMEWORK_H */
