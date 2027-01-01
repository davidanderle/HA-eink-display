#include "unity.h"
#include "app_error.h"

void setUp(void) {
    for(int e = ERROR_NONE + 1; e < ERROR_COUNT; e++) app_error_report(e, false);
}
void tearDown(void) {}

void test_first_one_is_reported(void) {
    TEST_ASSERT_EQUAL(ERROR_NONE, app_error_get());
    app_error_report(ERROR_NO_DATA, true);
    app_error_report(ERROR_STORAGE, true);
    TEST_ASSERT_EQUAL(ERROR_STORAGE, app_error_get());
    app_error_report(ERROR_STORAGE, false);
    TEST_ASSERT_EQUAL(ERROR_NO_DATA, app_error_get());
}

void test_screen_waits_for_a_second_failed_transfer(void) {
    app_error_report(ERROR_RESTART, true);
    app_error_report(ERROR_TRANSFER, true);
    TEST_ASSERT_EQUAL(ERROR_TRANSFER, app_error_get());
    TEST_ASSERT_EQUAL(ERROR_RESTART, app_error_get_visible());
    app_error_report(ERROR_TRANSFER, true);
    TEST_ASSERT_EQUAL(ERROR_TRANSFER, app_error_get_visible());
    // In a row
    app_error_report(ERROR_TRANSFER, false);
    app_error_report(ERROR_TRANSFER, true);
    TEST_ASSERT_EQUAL(ERROR_RESTART, app_error_get_visible());
}

void test_display_error_is_only_for_ha(void) {
    for(int i = 0; i < 300; i++) app_error_report(ERROR_DISPLAY, true); // Doesn't wrap around
    TEST_ASSERT_EQUAL(ERROR_DISPLAY, app_error_get());
    TEST_ASSERT_EQUAL(ERROR_NONE, app_error_get_visible());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_first_one_is_reported);
    RUN_TEST(test_screen_waits_for_a_second_failed_transfer);
    RUN_TEST(test_display_error_is_only_for_ha);
    return UNITY_END();
}
