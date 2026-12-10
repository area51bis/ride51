/*
 * core/defs.h - Compiler, OS and architecture detection plus basic macros.
 *
 * Included (directly or indirectly) by every translation unit. Contains no
 * code, only definitions. Pure C99; no OS headers.
 */
#ifndef CORE_DEFS_H
#define CORE_DEFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- Compiler ---------------------------------------------------------- */

#if defined(_MSC_VER) && !defined(__clang__)
#  define CORE_COMPILER_MSVC 1
#elif defined(__clang__)
#  define CORE_COMPILER_CLANG 1
#elif defined(__GNUC__)
#  define CORE_COMPILER_GCC 1
#else
#  error "Unsupported compiler"
#endif

#if defined(CORE_COMPILER_GCC) || defined(CORE_COMPILER_CLANG)
#  define CORE_COMPILER_GNU_LIKE 1
#endif

/* ---- Operating system -------------------------------------------------- */

#if defined(_WIN32)
#  define CORE_OS_WINDOWS 1
#elif defined(__linux__)
#  define CORE_OS_LINUX 1
#  define CORE_OS_POSIX 1
#elif defined(__APPLE__)
#  define CORE_OS_MACOS 1
#  define CORE_OS_POSIX 1
#else
#  error "Unsupported operating system"
#endif

/* ---- Architecture ------------------------------------------------------ */

#if defined(_M_X64) || defined(__x86_64__)
#  define CORE_ARCH_X64 1
#elif defined(_M_ARM64) || defined(__aarch64__)
#  define CORE_ARCH_ARM64 1
#else
#  error "Unsupported architecture (64-bit x86 or ARM required)"
#endif

/* ---- Host ---------------------------------------------------------------- */

/* The host as tool descriptors name it ("linux-x64"): which binaries of a
 * toolchain run here. CORE_HOST_EXE_SUFFIX ends the names of programs. */
#if defined(CORE_OS_WINDOWS)
#  define CORE_HOST_OS_NAME    "windows"
#  define CORE_HOST_EXE_SUFFIX ".exe"
#elif defined(CORE_OS_MACOS)
#  define CORE_HOST_OS_NAME    "macos"
#  define CORE_HOST_EXE_SUFFIX ""
#else
#  define CORE_HOST_OS_NAME    "linux"
#  define CORE_HOST_EXE_SUFFIX ""
#endif
#if defined(CORE_ARCH_X64)
#  define CORE_HOST_ARCH_NAME "x64"
#else
#  define CORE_HOST_ARCH_NAME "arm64"
#endif
#define CORE_HOST_ID CORE_HOST_OS_NAME "-" CORE_HOST_ARCH_NAME

/* ---- Build configuration ----------------------------------------------- */

#if !defined(NDEBUG)
#  define CORE_DEBUG 1
#endif

/* ---- Attributes -------------------------------------------------------- */

#if defined(CORE_COMPILER_MSVC)
#  define CORE_INLINE       static __inline
#  define CORE_FORCE_INLINE static __forceinline
#  define CORE_NOINLINE     __declspec(noinline)
#  define CORE_NORETURN     __declspec(noreturn)
#  define CORE_LIKELY(x)    (x)
#  define CORE_UNLIKELY(x)  (x)
#  define CORE_PRINTF_FMT(fmt_index, args_index)
#else
#  define CORE_INLINE       static inline
#  define CORE_FORCE_INLINE static inline __attribute__((always_inline))
#  define CORE_NOINLINE     __attribute__((noinline))
#  define CORE_NORETURN     __attribute__((noreturn))
#  define CORE_LIKELY(x)    __builtin_expect(!!(x), 1)
#  define CORE_UNLIKELY(x)  __builtin_expect(!!(x), 0)
#  define CORE_PRINTF_FMT(fmt_index, args_index) \
       __attribute__((format(printf, fmt_index, args_index)))
#endif

/* ---- C/C++ linkage ----------------------------------------------------- */

/* Every C header wraps its declarations so C++ UI code can call it (D-017). */
#if defined(__cplusplus)
#  define CORE_EXTERN_C_BEGIN extern "C" {
#  define CORE_EXTERN_C_END   }
#else
#  define CORE_EXTERN_C_BEGIN
#  define CORE_EXTERN_C_END
#endif

/* ---- Utility macros ---------------------------------------------------- */

#define CORE_UNUSED(x)          ((void)(x))
#define CORE_ARRAY_COUNT(a)     (sizeof(a) / sizeof((a)[0]))
#define CORE_MIN(a, b)          ((a) < (b) ? (a) : (b))
#define CORE_MAX(a, b)          ((a) > (b) ? (a) : (b))
#define CORE_CLAMP(x, lo, hi)   ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))
/* INT64_MAX and UINT64_MAX without their LL suffix, which C++98 has not (macOS's
 * <stdint.h> uses it). */
#define CORE_INT64_MAX          ((int64_t)(~(uint64_t)0 >> 1))
#define CORE_UINT64_MAX         (~(uint64_t)0)

#define CORE_CONCAT_INNER(a, b) a##b
#define CORE_CONCAT(a, b)       CORE_CONCAT_INNER(a, b)

/* C99 compile-time assertion: a negative array size fails to compile. */
#define CORE_STATIC_ASSERT(cond, name) \
    typedef char CORE_CONCAT(core_static_assert_, name)[(cond) ? 1 : -1]

/* Alignment helpers; `align` must be a power of two. */
#define CORE_IS_POW2(x)           ((x) != 0 && (((x) & ((x) - 1)) == 0))
#define CORE_ALIGN_UP(x, align)   (((x) + ((align) - 1)) & ~((size_t)(align) - 1))

/* Strictest fundamental alignment, used by allocators. */
#define CORE_MAX_ALIGN 16

#endif /* CORE_DEFS_H */
