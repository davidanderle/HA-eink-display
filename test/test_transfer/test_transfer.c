#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "transfer.h"

void setUp(void) {}
void tearDown(void) {}

// "123456789" is the standard check string of CRC32: 0xCBF43926
#define START(len, crc_lsb) {0x01, 0x01, len, 0, 0, 0, crc_lsb, 0x39, 0xF4, 0xCB}
static const uint8_t start[]     = START(9, 0x26);
static const uint8_t bad_crc[]   = START(9, 0x27);
static const uint8_t too_long[]  = {0x01, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0};
static const uint8_t data1[]     = {0x02, 0, 0, 0, 0, '1', '2', '3', '4', '5'};
static const uint8_t data2[]     = {0x02, 5, 0, 0, 0, '6', '7', '8', '9'};
static const uint8_t overflow[]  = {0x02, 5, 0, 0, 0, '6', '7', '8', '9', '0'};
#define FEED(frame) transfer_feed(&t, frame, sizeof(frame), &out)

static void test_message(void) {
    transfer_t t = {0};
    char *out = NULL;
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(start));
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(data1));
    // A restart drops what was received so far
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(start));
    TEST_ASSERT_EQUAL(TRANSFER_IN_PROGRESS, FEED(data1));
    TEST_ASSERT_EQUAL(TRANSFER_DONE, FEED(data2));
    TEST_ASSERT_EQUAL_STRING("123456789", out);
    free(out);
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data1));
}

static void test_errors(void) {
    transfer_t t = {0};
    char *out = NULL;
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data1)); // No start
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(too_long));
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, transfer_feed(&t, start, 0, &out));
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, transfer_feed(&t, start, 5, &out));

    FEED(start); // Skipped frame
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data2));

    FEED(start); FEED(data1); // Duplicated frame
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data1));

    FEED(start); FEED(data1);
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(overflow));

    FEED(bad_crc); FEED(data1);
    TEST_ASSERT_EQUAL(TRANSFER_ERROR, FEED(data2));
    TEST_ASSERT_NULL(out);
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
