#include <math.h>
#include <stdlib.h>
#include "unity.h"
#include "battery_level.h"

void setUp(void) {}
void tearDown(void) {}

static uint8_t first(uint32_t mv) {
    return battery_level_update(&(battery_level_t){0}, mv, 64);
}

void test_curve(void) {
    TEST_ASSERT_EQUAL(0, first(0));
    TEST_ASSERT_EQUAL(0, first(3300));
    TEST_ASSERT_EQUAL(5, first(3500));
    TEST_ASSERT_EQUAL(45, first(3750));
    TEST_ASSERT_EQUAL(85, first(4050));
    TEST_ASSERT_EQUAL(100, first(4200));
    TEST_ASSERT_EQUAL(100, first(5000));
}

// Every percent is shown on the way down and up again, and both ends are reached
void test_steps(void) {
    battery_level_t level = {0};
    uint8_t last = battery_level_update(&level, 4200, 1);
    for(int mv = 4200; mv >= 3300; mv--) {
        const uint8_t p = battery_level_update(&level, mv, 1);
        TEST_ASSERT_TRUE(p == last || p == last - 1);
        last = p;
    }
    TEST_ASSERT_EQUAL(0, last);
    for(int mv = 3300; mv <= 4200; mv++) {
        const uint8_t p = battery_level_update(&level, mv, 1);
        TEST_ASSERT_TRUE(p == last || p == last + 1);
        last = p;
    }
    TEST_ASSERT_EQUAL(100, last);
}

static float noise(float deviation) {
    const float u = (rand() + 1.0f)/(RAND_MAX + 2.0f), v = (rand() + 1.0f)/(RAND_MAX + 2.0f);
    return deviation*sqrtf(-2*logf(u))*cosf(6.2831853f*v);
}

// 70% to 30% in 200 hours with a reading a minute, that has the noise of the ADC
void test_noise(void) {
    battery_level_t level = {0};
    const int n = 200*60;
    int changes = 0, last = -1;
    srand(1);
    for(int i = 0; i < n; i++) {
        const float percent = 70 - 40.0f*i/n;
        const float mv = percent > 55 ? 3800 + (percent - 55)*100/15
                       : percent > 35 ? 3700 + (percent - 35)*5 : 3600 + (percent - 15)*5;
        const int p = battery_level_update(&level, lroundf(mv + noise(20)), 64);
        if(last >= 0 && p != last) changes++;
        last = p;
        if(i > 64) TEST_ASSERT_FLOAT_WITHIN(3, percent, p);
    }
    TEST_ASSERT_INT_WITHIN(10, 45, changes);
}

// The voltage jumps when a charger is connected
void test_settles(void) {
    battery_level_t level = {0};
    for(int i = 0; i < 100; i++) battery_level_update(&level, 4050, 64);
    TEST_ASSERT_EQUAL(85, level.percent);
    TEST_ASSERT_EQUAL(85, battery_level_update(&level, 4090, 64));
    for(int i = 0; i < 400; i++) battery_level_update(&level, 4090, 64);
    TEST_ASSERT_UINT8_WITHIN(1, 89, level.percent);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_curve);
    RUN_TEST(test_steps);
    RUN_TEST(test_noise);
    RUN_TEST(test_settles);
    return UNITY_END();
}
