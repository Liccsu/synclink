/**
 * test_main.c - 汇总运行所有测试套件
 */
#include "test_framework.h"

void run_codec_tests(test_ctx_t *ctx);
void run_synclink_tests(test_ctx_t *ctx);
void run_command_tests(test_ctx_t *ctx);
void run_instance_tests(test_ctx_t *ctx);

int main(void)
{
    test_ctx_t ctx;
    TEST_BEGIN(&ctx);

    printf("=== codec tests ===\n");
    run_codec_tests(&ctx);
    printf("\n=== command tests ===\n");
    run_command_tests(&ctx);
    printf("\n=== synclink tests ===\n");
    run_synclink_tests(&ctx);
    printf("\n=== instance tests ===\n");
    run_instance_tests(&ctx);

    printf("\nTOTAL: %d checks, %d failures\n", ctx.checks, ctx.failures);
    return ctx.failures == 0 ? 0 : 1;
}
