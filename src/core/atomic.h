/*
 * core/atomic.h - Atomic operations and a spin lock (D-003: C99 + intrinsics).
 *
 * Implemented with compiler intrinsics only (GCC/Clang __atomic builtins,
 * MSVC _Interlocked* intrinsics), so core stays free of OS headers.
 *
 * Memory ordering: loads are acquire, stores are release, and read-modify-write
 * operations are sequentially consistent. That is enough for the SPSC
 * queues, reference counts and flags used in this code base.
 */
#ifndef CORE_ATOMIC_H
#define CORE_ATOMIC_H

#include "core/defs.h"

#if defined(CORE_COMPILER_MSVC)
#  include <intrin.h>
#endif

CORE_EXTERN_C_BEGIN

typedef struct CoreAtomicI32 { volatile int32_t value; } CoreAtomicI32;
typedef struct CoreAtomicI64 { volatile int64_t value; } CoreAtomicI64;
typedef struct CoreAtomicPtr { void *volatile value; } CoreAtomicPtr;

#if defined(CORE_COMPILER_GNU_LIKE)

CORE_FORCE_INLINE int32_t core_atomic_load_i32(const CoreAtomicI32 *a)
{ return __atomic_load_n(&a->value, __ATOMIC_ACQUIRE); }
CORE_FORCE_INLINE void core_atomic_store_i32(CoreAtomicI32 *a, int32_t v)
{ __atomic_store_n(&a->value, v, __ATOMIC_RELEASE); }
CORE_FORCE_INLINE int32_t core_atomic_add_i32(CoreAtomicI32 *a, int32_t v) /* returns old */
{ return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST); }
CORE_FORCE_INLINE int32_t core_atomic_exchange_i32(CoreAtomicI32 *a, int32_t v)
{ return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST); }
CORE_FORCE_INLINE bool core_atomic_cas_i32(CoreAtomicI32 *a, int32_t expected, int32_t desired)
{ return __atomic_compare_exchange_n(&a->value, &expected, desired, false,
                                     __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }

CORE_FORCE_INLINE int64_t core_atomic_load_i64(const CoreAtomicI64 *a)
{ return __atomic_load_n(&a->value, __ATOMIC_ACQUIRE); }
CORE_FORCE_INLINE void core_atomic_store_i64(CoreAtomicI64 *a, int64_t v)
{ __atomic_store_n(&a->value, v, __ATOMIC_RELEASE); }
CORE_FORCE_INLINE int64_t core_atomic_add_i64(CoreAtomicI64 *a, int64_t v)
{ return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST); }

CORE_FORCE_INLINE void *core_atomic_load_ptr(const CoreAtomicPtr *a)
{ return __atomic_load_n(&a->value, __ATOMIC_ACQUIRE); }
CORE_FORCE_INLINE void core_atomic_store_ptr(CoreAtomicPtr *a, void *v)
{ __atomic_store_n(&a->value, v, __ATOMIC_RELEASE); }
CORE_FORCE_INLINE void *core_atomic_exchange_ptr(CoreAtomicPtr *a, void *v)
{ return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST); }

CORE_FORCE_INLINE void core_cpu_relax(void)
{
#  if defined(CORE_ARCH_X64)
    __builtin_ia32_pause();
#  else
    __asm__ __volatile__("yield");
#  endif
}

#else /* MSVC */

/* Plain volatile accesses are not ordered under /volatile:iso (the ARM64
 * default), so loads use a no-op compare-exchange. It is a full barrier,
 * correct on every MSVC target, and its cost does not matter at our call sites. */
CORE_FORCE_INLINE int32_t core_atomic_load_i32(const CoreAtomicI32 *a)
{ return _InterlockedCompareExchange((volatile long *)&a->value, 0, 0); }
CORE_FORCE_INLINE void core_atomic_store_i32(CoreAtomicI32 *a, int32_t v)
{ _InterlockedExchange((volatile long *)&a->value, v); }
CORE_FORCE_INLINE int32_t core_atomic_add_i32(CoreAtomicI32 *a, int32_t v)
{ return _InterlockedExchangeAdd((volatile long *)&a->value, v); }
CORE_FORCE_INLINE int32_t core_atomic_exchange_i32(CoreAtomicI32 *a, int32_t v)
{ return _InterlockedExchange((volatile long *)&a->value, v); }
CORE_FORCE_INLINE bool core_atomic_cas_i32(CoreAtomicI32 *a, int32_t expected, int32_t desired)
{ return _InterlockedCompareExchange((volatile long *)&a->value, desired, expected) == expected; }

CORE_FORCE_INLINE int64_t core_atomic_load_i64(const CoreAtomicI64 *a)
{ return _InterlockedCompareExchange64((volatile __int64 *)&a->value, 0, 0); }
CORE_FORCE_INLINE void core_atomic_store_i64(CoreAtomicI64 *a, int64_t v)
{ _InterlockedExchange64(&a->value, v); }
CORE_FORCE_INLINE int64_t core_atomic_add_i64(CoreAtomicI64 *a, int64_t v)
{ return _InterlockedExchangeAdd64(&a->value, v); }

CORE_FORCE_INLINE void *core_atomic_load_ptr(const CoreAtomicPtr *a)
{ return _InterlockedCompareExchangePointer((void *volatile *)&a->value, NULL, NULL); }
CORE_FORCE_INLINE void core_atomic_store_ptr(CoreAtomicPtr *a, void *v)
{ _InterlockedExchangePointer(&a->value, v); }
CORE_FORCE_INLINE void *core_atomic_exchange_ptr(CoreAtomicPtr *a, void *v)
{ return _InterlockedExchangePointer(&a->value, v); }

CORE_FORCE_INLINE void core_cpu_relax(void)
{
#  if defined(CORE_ARCH_X64)
    _mm_pause();
#  else
    __yield();
#  endif
}

#endif

/*
 * Spin lock for very short critical sections (allocation tracking, logging).
 * Never hold it across blocking calls. Zero-initialised means unlocked.
 */
typedef struct CoreSpinLock { CoreAtomicI32 locked; } CoreSpinLock;

CORE_INLINE void core_spin_lock(CoreSpinLock *lock)
{
    while (core_atomic_exchange_i32(&lock->locked, 1) != 0) {
        while (core_atomic_load_i32(&lock->locked) != 0) {
            core_cpu_relax();
        }
    }
}

CORE_INLINE void core_spin_unlock(CoreSpinLock *lock)
{
    core_atomic_store_i32(&lock->locked, 0);
}

CORE_EXTERN_C_END

#endif /* CORE_ATOMIC_H */
