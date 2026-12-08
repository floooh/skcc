// LLM maintained
// base: common includes, asserts, fatal errors.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#define SKCC_VERSION "0.1.0"

// exit codes
#define SKCC_EXIT_OK (0)
#define SKCC_EXIT_USER_ERROR (10)
#define SKCC_EXIT_INTERNAL_ERROR (20)

#define SKCC_ASSERT(c) do { if (!(c)) { skcc_assert_failed(#c, __FILE__, __LINE__); } } while (0)
// always-on check (also in release), not an optimizer hint like
// __builtin_unreachable()
#define SKCC_ASSERT_UNREACHABLE() skcc_assert_failed("unreachable", __FILE__, __LINE__)
#define SKCC_COUNTOF(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define SKCC_MIN(a, b) (((a) < (b)) ? (a) : (b))
#define SKCC_MAX(a, b) (((a) > (b)) ? (a) : (b))

// noreturn: code after SKCC_ASSERT_UNREACHABLE() is dead, do not write
// a 'return' after it (MSVC C4702, clang -Wunreachable-code-return)
#if defined(__GNUC__) || defined(__clang__)
#define SKCC_NORETURN __attribute__((noreturn))
#elif defined(_MSC_VER)
#define SKCC_NORETURN __declspec(noreturn)
#else
#define SKCC_NORETURN
#endif

// print an internal error and abort
SKCC_NORETURN void skcc_assert_failed(const char* cond, const char* file, int line);
// print a fatal message (e.g. out of memory) and exit
SKCC_NORETURN void skcc_fatal(const char* msg);
