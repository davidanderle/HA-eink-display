#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "json_pool.h"

static size_t heap_calls;
static bool is_heap_full;
static void *counting_malloc(size_t size) {
    heap_calls++;
    return is_heap_full ? NULL : malloc(size);
}

void setUp(void) { json_pool_init(counting_malloc); }
void tearDown(void) {}

// Random blocks keep their content, whatever happens to the others
void test_random(void) {
    enum { N = 500 };
    static uint8_t *ptr[N];
    static size_t size[N];
    for(int n = 0; n < 200000; n++) {
        const int i = rand() % N;
        if(ptr[i]) {
            for(size_t k = 0; k < size[i]; k++) TEST_ASSERT_EQUAL_UINT8(i + k, ptr[i][k]);
            json_pool_free(ptr[i]);
            ptr[i] = NULL;
        } else {
            size[i] = rand() % (rand() % 8 ? 100 : 5000);
            ptr[i] = json_pool_malloc(size[i]);
            TEST_ASSERT_NOT_NULL(ptr[i]);
            TEST_ASSERT_EQUAL(0, (uintptr_t)ptr[i] % sizeof(void*));
            for(size_t k = 0; k < size[i]; k++) ptr[i][k] = i + k;
        }
    }
    for(int i = 0; i < N; i++) json_pool_free(ptr[i]);
}

void test_reuse(void) {
    void *p[1000];
    for(int i = 0; i < 1000; i++) p[i] = json_pool_malloc(48);
    for(int i = 0; i < 1000; i++) json_pool_free(p[i]);
    // The same again doesn't need the heap
    heap_calls = 0;
    for(int i = 0; i < 1000; i++) p[i] = json_pool_malloc(48);
    for(int i = 0; i < 1000; i++) json_pool_free(p[i]);
    TEST_ASSERT_EQUAL(0, heap_calls);
}

void test_out_of_memory(void) {
    is_heap_full = true;
    TEST_ASSERT_NULL(json_pool_malloc(1000));
    TEST_ASSERT_NULL(json_pool_malloc(SIZE_MAX));
    int n = 0;
    while(json_pool_malloc(80) != NULL) n++;
    TEST_ASSERT_LESS_THAN(100000, n);
    is_heap_full = false;
    TEST_ASSERT_NOT_NULL(json_pool_malloc(80));
    json_pool_free(NULL);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_random);
    RUN_TEST(test_reuse);
    RUN_TEST(test_out_of_memory);
    return UNITY_END();
}
