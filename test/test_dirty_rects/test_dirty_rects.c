#include <stdlib.h>
#include "unity.h"
#include "dirty_rects.h"

void setUp(void) {}
void tearDown(void) {}

static void test_distant_areas_stay_separate(void) {
    dirty_rects_t l = {0};
    dirty_rects_add(&l, (stRectangle_t){0, 0, 40, 40});
    dirty_rects_add(&l, (stRectangle_t){1800, 1300, 40, 40});
    TEST_ASSERT_EQUAL(2, l.count);
}

static void test_chunks_of_an_area_are_joined(void) {
    dirty_rects_t l = {0};
    dirty_rects_add(&l, (stRectangle_t){0, 0, 936, 1404});
    dirty_rects_add(&l, (stRectangle_t){936, 0, 936, 1404});
    TEST_ASSERT_EQUAL(1, l.count);
    TEST_ASSERT_EQUAL(1872, l.rects[0].width);
    TEST_ASSERT_EQUAL(1404, l.rects[0].height);
}

// The rectangles must cover all that was added and never overlap
static void test_random_areas(void) {
    enum { W = 64, H = 48 };
    srand(1);
    for(int run = 0; run < 2000; run++) {
        dirty_rects_t l = {0};
        static uint8_t want[H][W], got[H][W];
        for(int i = 0; i < W*H; i++) want[0][i] = got[0][i] = 0;

        for(int n = 0; n < 20; n++) {
            const uint16_t x = rand() % W, y = rand() % H;
            const stRectangle_t r = {x, y, 1 + rand() % ((W - x + 3)/4), 1 + rand() % ((H - y + 3)/4)};
            for(int j = 0; j < r.height; j++)
                for(int i = 0; i < r.width; i++) want[y + j][x + i] = 1;
            dirty_rects_add(&l, r);
        }

        TEST_ASSERT_LESS_OR_EQUAL(DIRTY_RECTS_MAX, l.count);
        for(uint32_t k = 0; k < l.count; k++)
            for(int j = 0; j < l.rects[k].height; j++)
                for(int i = 0; i < l.rects[k].width; i++) got[l.rects[k].y + j][l.rects[k].x + i]++;
        for(int i = 0; i < W*H; i++) {
            TEST_ASSERT_LESS_OR_EQUAL(1, got[0][i]);
            TEST_ASSERT_GREATER_OR_EQUAL(want[0][i], got[0][i]);
        }
    }
}

static int run_tests(void) {
    UNITY_BEGIN();
    RUN_TEST(test_distant_areas_stay_separate);
    RUN_TEST(test_chunks_of_an_area_are_joined);
    RUN_TEST(test_random_areas);
    return UNITY_END();
}

#ifdef ESP_PLATFORM
void app_main(void) { run_tests(); }
#else
int main(void) { return run_tests(); }
#endif
