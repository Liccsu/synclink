/**
 * test_framework.h - 极简单元测试断言宏（纯 C，无外部依赖）
 *
 * 用法:
 *   static int g_fail;   // 每个测试文件定义计数
 *   TEST(name) { ... CHECK(cond); CHECK_EQ(a, b); }
 *   在 main 中调用各测试函数并汇总。
 */
#ifndef TEST_FRAMEWORK_H
#define TEST_FRAMEWORK_H

#include <stdio.h>

/* 测试运行上下文 */
typedef struct {
    int checks;
    int failures;
} test_ctx_t;

#define TEST_BEGIN(ctx) do { (ctx)->checks = 0; (ctx)->failures = 0; } while (0)

/* 断言布尔表达式为真 */
#define CHECK(ctx, cond) do {                                                  \
    (ctx)->checks++;                                                           \
    if (!(cond)) {                                                             \
        (ctx)->failures++;                                                     \
        printf("  FAIL %s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond);        \
    }                                                                          \
} while (0)

/* 断言两个整数相等 */
#define CHECK_EQ_INT(ctx, a, b) do {                                           \
    long _va = (long)(a);                                                      \
    long _vb = (long)(b);                                                      \
    (ctx)->checks++;                                                           \
    if (_va != _vb) {                                                          \
        (ctx)->failures++;                                                     \
        printf("  FAIL %s:%d: %s(%ld) != %s(%ld)\n",                           \
               __FILE__, __LINE__, #a, _va, #b, _vb);                          \
    }                                                                          \
} while (0)

/* 运行一个测试函数（签名 void fn(test_ctx_t*)），打印结果 */
#define RUN_TEST(ctx, fn) do {                                                 \
    int _before = (ctx)->failures;                                            \
    printf("RUN  %s\n", #fn);                                                  \
    fn(ctx);                                                                   \
    printf("%s %s\n", ((ctx)->failures == _before) ? "PASS" : "FAIL", #fn);   \
} while (0)

#endif /* TEST_FRAMEWORK_H */
