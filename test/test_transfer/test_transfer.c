#include <string.h>
#include "unity.h"
#include "transfer.h"

void setUp(void) {}
void tearDown(void) {}

#define START(version, len) {0x01, version, len, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, \
                             1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}
static const uint8_t start[]     = START(2, 9);
static const uint8_t old_start[] = START(1, 9);
static const uint8_t empty[]     = START(2, 0);
static const uint8_t too_long[]  = {0x01, 0x02, 0xFF, 0xFF, 0xFF, 0xFF, [25] = 0};
static const uint8_t data1[]     = {0x02, 0, 0, 0, 0, '1', '2', '3', '4', '5'};
static const uint8_t data2[]     = {0x02, 5, 0, 0, 0, '6', '7', '8', '9'};
static const uint8_t overflow[]  = {0x02, 5, 0, 0, 0, '6', '7', '8', '9', '0'};
#define FEED(frame) transfer_feed(&t, frame, sizeof(frame))

static void test_message(void) {
    transfer_t t = {0};
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(start));
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(data1));
    // A restart drops what was received so far
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(start));
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(data1));
    TEST_ASSERT_EQUAL(TRANSFER_DONE, FEED(data2));
    TEST_ASSERT_EQUAL(9, t.length);
    TEST_ASSERT_EQUAL_MEMORY("123456789", t.data, 9);
    TEST_ASSERT_EQUAL_MEMORY(start, t.start, sizeof(start));
    transfer_reset(&t);
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data1));
}

static void test_errors(void) {
    transfer_t t = {0};
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data1)); // No start
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(old_start));
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(empty));
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(too_long));
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, transfer_feed(&t, start, 0));
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, transfer_feed(&t, start, 5));

    FEED(start); // Too short
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, transfer_feed(&t, data1, 5));
    FEED(start);
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, transfer_feed(&t, data1, 3));

    FEED(start); // Skipped frame
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data2));

    FEED(start); FEED(data1); // Duplicated frame
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data1));

    FEED(start); FEED(data1);
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(overflow));

    FEED(start); FEED(data1); FEED(data2); // After the end
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data2));
    TEST_ASSERT_NULL(t.data);
}

static int run_tests(void) {
    UNITY_BEGIN();
    RUN_TEST(test_message);
    RUN_TEST(test_errors);
    return UNITY_END();
}

#ifdef ESP_PLATFORM
void app_main(void) { run_tests(); }
#else
int main(void) { return run_tests(); }
#endif
