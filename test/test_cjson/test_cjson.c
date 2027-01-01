#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "cJSON.h"

// Only the numbers are tested, as the rest is the same as the original cJSON

void setUp(void) {}
void tearDown(void) {}

static void check(const char *in, const char *out, int valueint) {
    cJSON *n = cJSON_Parse(in);
    TEST_ASSERT_TRUE_MESSAGE(cJSON_IsNumber(n), in);
    TEST_ASSERT_EQUAL_INT_MESSAGE(valueint, cJSON_GetInt(n), in);
    char *text = cJSON_PrintUnformatted(n);
    TEST_ASSERT_EQUAL_STRING(out, text);
    cJSON_free(text);
    cJSON_Delete(n);
}

void test_parse_and_print(void) {
    check("0", "0", 0);
    check("-0.0", "0", 0);
    check("7.9", "7.9", 7);
    check("-0.05", "-0.05", 0);
    check("21.50", "21.5", 21);
    check("100", "100", 100);
    check("1798647720", "1798647720", 1798647720);
    check("5e3", "5000", 5000);
    check("1.25E+1", "12.5", 12);
    check("125e-2", "1.25", 1);
    // Extra digits are dropped
    check("0.123456789123", "0.123456789", 0);
    check("3.3333333333333335", "3.333333333", 3);
    check("1e-300", "0", 0);
    // Out of range
    check("3000000000", "3000000000", INT32_MAX);
    check("-1e99", "-1000000000000000", INT32_MIN);
    check("99999999999999999999999", "1000000000000000", INT32_MAX);
}

void test_invalid(void) {
    static const char *const in[] = {"-", "-.5", ".5", "+1", "[1.2.3]", "[1e]", "[--1]", "[1-]"};
    for(size_t i = 0; i < sizeof(in)/sizeof(in[0]); i++) TEST_ASSERT_NULL_MESSAGE(cJSON_Parse(in[i]), in[i]);
}

void test_compare(void) {
    static const struct { const char *a, *b; bool equal; } cases[] = {
        {"1.0", "1", true}, {"0.10", "1e-1", true}, {"-2.5", "-2.50", true},
        {"1.1", "1.10001", false}, {"5", "-5", false}, {"15", "1.5", false},
        {"{\"a\":1,\"b\":{\"c\":[1,{\"d\":2}]}}", "{\"b\":{\"c\":[1,{\"d\":2}]},\"a\":1}", true},
        {"{\"a\":1,\"b\":{\"c\":[1,{\"d\":2}]}}", "{\"a\":1,\"b\":{\"c\":[1,{\"d\":3}]}}", false},
        // One is a subset of the other
        {"{\"a\":1}", "{\"a\":1,\"b\":2}", false}, {"{\"a\":1,\"b\":2}", "{\"a\":1}", false},
        {"{\"a\":{\"b\":1}}", "{\"a\":{\"b\":1,\"c\":1}}", false}, {"{}", "{\"a\":1}", false},
    };
    for(size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        cJSON *a = cJSON_Parse(cases[i].a), *b = cJSON_Parse(cases[i].b);
        TEST_ASSERT_EQUAL_MESSAGE(cases[i].equal, cJSON_Compare(a, b, true), cases[i].a);
        cJSON_Delete(a);
        cJSON_Delete(b);
    }
}

// Against the doubles of the PC
void test_conversions(void) {
    for(int i = 0; i < 100000; i++) {
        const int decimals = rand() % 5;
        const double value = (rand() % 2000000 - 1000000) / pow(10, decimals);
        char in[32];
        snprintf(in, sizeof(in), "%.*f", decimals, value);
        cJSON *n = cJSON_Parse(in);
        TEST_ASSERT_TRUE(cJSON_IsNumber(n));
        TEST_ASSERT_EQUAL_FLOAT((float)value, cJSON_GetFloat(n));
        // The small offset makes the halves round away from zero, like they should
        const double offset = value < 0 ? -1e-7 : 1e-7;
        TEST_ASSERT_EQUAL_INT64(llround(value + offset), cJSON_GetFixed(n, 0));
        TEST_ASSERT_EQUAL_INT64(llround(value*10 + offset), cJSON_GetFixed(n, 1));
        cJSON_Delete(n);
    }
    TEST_ASSERT_TRUE(isnan(cJSON_GetFloat(NULL)));
    TEST_ASSERT_EQUAL_INT64(0, cJSON_GetFixed(NULL, 1));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parse_and_print);
    RUN_TEST(test_invalid);
    RUN_TEST(test_compare);
    RUN_TEST(test_conversions);
    return UNITY_END();
}
