// Minimal test runner: TEST(name) { CHECK(...); }
#pragma once

#include <math.h>

struct TestCase {
    const char* name;
    void (*fn)();
    TestCase* next;
};

void test_register(TestCase* t);
void test_fail(const char* file, int line, const char* expr);

struct TestRegistrar {
    explicit TestRegistrar(TestCase* t) { test_register(t); }
};

#define TEST(name)                                                   \
    static void test_fn_##name();                                    \
    static TestCase test_case_##name = {#name, test_fn_##name, nullptr}; \
    static TestRegistrar test_reg_##name(&test_case_##name);         \
    static void test_fn_##name()

#define CHECK(cond)                                         \
    do {                                                    \
        if (!(cond)) test_fail(__FILE__, __LINE__, #cond); \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(fabs((double)(a) - (double)(b)) <= (double)(eps))
