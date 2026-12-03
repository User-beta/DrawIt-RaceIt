#include <stdio.h>
#include <string.h>

#include "test.h"

static TestCase* g_tests = nullptr;
static int g_failures = 0;
static const char* g_current = "";

void test_register(TestCase* t) {
    t->next = g_tests;
    g_tests = t;
}

void test_fail(const char* file, int line, const char* expr) {
    g_failures++;
    printf("  FAIL %s: %s (%s:%d)\n", g_current, expr, file, line);
}

int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : nullptr;
    // Run in registration order (the list is built backwards).
    TestCase* list[512];
    int n = 0;
    for (TestCase* t = g_tests; t && n < 512; t = t->next) list[n++] = t;
    int run = 0;
    for (int i = n - 1; i >= 0; i--) {
        if (filter && !strstr(list[i]->name, filter)) continue;
        g_current = list[i]->name;
        int before = g_failures;
        list[i]->fn();
        run++;
        if (g_failures == before) printf("  ok   %s\n", list[i]->name);
    }
    printf("%d tests, %d failures\n", run, g_failures);
    return g_failures ? 1 : 0;
}
