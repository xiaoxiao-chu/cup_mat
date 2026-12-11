/*
 * 核心状态机主机端单元测试（不需要 ESP32 硬件）
 *
 * 编译运行（在 cup_mat_fw 目录下，需要 gcc）：
 *   gcc -std=c11 -Wall -Wextra -Werror \
 *       -I components/common/include -I components/control/include \
 *       components/control/control_logic.c test/host/control_logic_test.c \
 *       -o build_host_test && ./build_host_test
 *
 * 覆盖场景：
 *   1. 初始状态与完整流程（放杯 -> 逐秒倒计时 -> 到时提醒 -> 取杯回待机）
 *   2. 计时中提前取杯（取消本轮，不再触发提醒）
 *   3. 提醒中重复"放杯"被忽略
 *   4. 计时中重复"放杯"不重置截止时间
 *   5. 空闲时"取杯"无副作用
 *   6. 32 位毫秒时间戳回绕
 */
#include <stdint.h>
#include <stdio.h>

#include "control_logic.h"

static int g_fail_count = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("FAIL @ line %d: %s\n", __LINE__, #cond);            \
            g_fail_count++;                                             \
        }                                                               \
    } while (0)

/* 场景 1：完整流程 */
static void test_normal_flow(void)
{
    printf("[1] normal flow\n");
    ctrl_logic_t c;
    ctrl_logic_init(&c, 10);

    CHECK(c.state == CUP_STATE_IDLE);
    CHECK(ctrl_logic_remaining_s(&c, 0) == 0);

    /* 放杯：t=1000ms */
    uint32_t f = ctrl_logic_step(&c, CUP_EDGE_PLACED, 1000);
    CHECK(c.state == CUP_STATE_COUNTING);
    CHECK(f & CTRL_FLAG_STATE_CHANGED);
    CHECK(f & CTRL_FLAG_REMAINING_CHANGED);
    CHECK(ctrl_logic_remaining_s(&c, 1000) == 10);

    /* 1 秒后剩 9 秒 */
    f = ctrl_logic_step(&c, CUP_EDGE_NONE, 2000);
    CHECK(!(f & CTRL_FLAG_STATE_CHANGED));
    CHECK(f & CTRL_FLAG_REMAINING_CHANGED);
    CHECK(ctrl_logic_remaining_s(&c, 2000) == 9);

    /* 半秒后无变化（仍是 9） */
    f = ctrl_logic_step(&c, CUP_EDGE_NONE, 2500);
    CHECK(!(f & CTRL_FLAG_REMAINING_CHANGED));

    /* 最后一秒：deadline - 999ms 时向上取整仍是 1 */
    CHECK(ctrl_logic_remaining_s(&c, 10999) == 1);
    CHECK(ctrl_logic_remaining_s(&c, 11000) == 0);

    /* 到时：t=11000ms */
    f = ctrl_logic_step(&c, CUP_EDGE_NONE, 11000);
    CHECK(c.state == CUP_STATE_ALERTING);
    CHECK(f & CTRL_FLAG_STATE_CHANGED);
    CHECK(f & CTRL_FLAG_TIMEOUT);

    /* 提醒中继续推进，状态不变 */
    f = ctrl_logic_step(&c, CUP_EDGE_NONE, 60000);
    CHECK(c.state == CUP_STATE_ALERTING);
    CHECK(!(f & CTRL_FLAG_STATE_CHANGED));

    /* 取杯：回待机 */
    f = ctrl_logic_step(&c, CUP_EDGE_REMOVED, 61000);
    CHECK(c.state == CUP_STATE_IDLE);
    CHECK(f & CTRL_FLAG_STATE_CHANGED);
    CHECK(!(f & CTRL_FLAG_TIMEOUT));
}

/* 场景 2：计时中提前取杯 */
static void test_early_remove(void)
{
    printf("[2] early remove cancels\n");
    ctrl_logic_t c;
    ctrl_logic_init(&c, 10);

    ctrl_logic_step(&c, CUP_EDGE_PLACED, 0);
    CHECK(c.state == CUP_STATE_COUNTING);

    uint32_t f = ctrl_logic_step(&c, CUP_EDGE_REMOVED, 5000);
    CHECK(c.state == CUP_STATE_IDLE);
    CHECK(f & CTRL_FLAG_STATE_CHANGED);

    /* 原截止时刻（t=10000）已过，但不应再触发提醒 */
    f = ctrl_logic_step(&c, CUP_EDGE_NONE, 20000);
    CHECK(c.state == CUP_STATE_IDLE);
    CHECK(!(f & CTRL_FLAG_TIMEOUT));
}

/* 场景 3：提醒中重复放杯被忽略 */
static void test_place_ignored_while_alerting(void)
{
    printf("[3] place ignored while alerting\n");
    ctrl_logic_t c;
    ctrl_logic_init(&c, 1);

    ctrl_logic_step(&c, CUP_EDGE_PLACED, 0);
    ctrl_logic_step(&c, CUP_EDGE_NONE, 1000);
    CHECK(c.state == CUP_STATE_ALERTING);

    uint32_t f = ctrl_logic_step(&c, CUP_EDGE_PLACED, 1500);
    CHECK(c.state == CUP_STATE_ALERTING);
    CHECK(!(f & CTRL_FLAG_STATE_CHANGED));
}

/* 场景 4：计时中重复放杯不重置截止时间 */
static void test_place_ignored_while_counting(void)
{
    printf("[4] place ignored while counting\n");
    ctrl_logic_t c;
    ctrl_logic_init(&c, 10);

    ctrl_logic_step(&c, CUP_EDGE_PLACED, 0);      /* deadline = 10000 */
    ctrl_logic_step(&c, CUP_EDGE_NONE, 4000);
    ctrl_logic_step(&c, CUP_EDGE_PLACED, 4000);   /* 干扰事件，应被忽略 */

    /* 若截止时间被重置，到这里仍会继续计时；这里验证按时触发 */
    CHECK(ctrl_logic_remaining_s(&c, 4000) == 6);
    ctrl_logic_step(&c, CUP_EDGE_NONE, 10000);
    CHECK(c.state == CUP_STATE_ALERTING);
}

/* 场景 5：空闲时取杯无副作用 */
static void test_remove_while_idle(void)
{
    printf("[5] remove while idle is harmless\n");
    ctrl_logic_t c;
    ctrl_logic_init(&c, 10);

    uint32_t f = ctrl_logic_step(&c, CUP_EDGE_REMOVED, 100);
    CHECK(c.state == CUP_STATE_IDLE);
    CHECK(f == CTRL_FLAG_NONE);
}

/* 场景 6：32 位毫秒时间戳回绕 */
static void test_time_wraparound(void)
{
    printf("[6] 32-bit time wraparound\n");
    ctrl_logic_t c;
    ctrl_logic_init(&c, 10);

    uint32_t start = 0xFFFFFF00u;             /* 距回绕还有 256ms */
    ctrl_logic_step(&c, CUP_EDGE_PLACED, start);
    CHECK(c.state == CUP_STATE_COUNTING);
    CHECK(ctrl_logic_remaining_s(&c, start) == 10);

    /* 回绕后 3 秒：剩余 7 秒 */
    uint32_t now3s = start + 3000u;           /* 自然回绕 */
    CHECK(ctrl_logic_remaining_s(&c, now3s) == 7);

    /* 回绕后 10 秒：到时 */
    uint32_t now10s = start + 10000u;
    uint32_t f = ctrl_logic_step(&c, CUP_EDGE_NONE, now10s);
    CHECK(c.state == CUP_STATE_ALERTING);
    CHECK(f & CTRL_FLAG_TIMEOUT);
}

static void test_next_round_and_repeats(void)
{
    ctrl_logic_t ctx; ctrl_logic_init(&ctx, 10);
    ctrl_logic_step(&ctx, CUP_EDGE_PLACED, 1000);
    ctrl_logic_set_duration(&ctx, 30);
    CHECK(ctrl_logic_remaining_s(&ctx, 6000) == 5);
    CHECK(ctrl_logic_step(&ctx, CUP_EDGE_NONE, 11000) & CTRL_FLAG_TIMEOUT);
    CHECK(!(ctrl_logic_step(&ctx, CUP_EDGE_NONE, 70999) & CTRL_FLAG_REPEAT_ALERT));
    CHECK(ctrl_logic_step(&ctx, CUP_EDGE_NONE, 71000) & CTRL_FLAG_REPEAT_ALERT);
    CHECK(ctrl_logic_step(&ctx, CUP_EDGE_NONE, 131000) & CTRL_FLAG_REPEAT_ALERT);
    CHECK(!(ctrl_logic_step(&ctx, CUP_EDGE_NONE, 191000) & CTRL_FLAG_REPEAT_ALERT));
    ctrl_logic_step(&ctx, CUP_EDGE_REMOVED, 192000);
    ctrl_logic_step(&ctx, CUP_EDGE_PLACED, 193000);
    CHECK(ctrl_logic_remaining_s(&ctx, 193000) == 30);
    CHECK(ctrl_logic_remaining_s(&ctx, 224000) == 0);
}

int main(void)
{
    test_next_round_and_repeats();
    test_normal_flow();
    test_early_remove();
    test_place_ignored_while_alerting();
    test_place_ignored_while_counting();
    test_remove_while_idle();
    test_time_wraparound();

    if (g_fail_count == 0) {
        printf("\nAll tests passed.\n");
        return 0;
    }
    printf("\n%d test(s) FAILED.\n", g_fail_count);
    return 1;
}