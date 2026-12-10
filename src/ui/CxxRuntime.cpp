/*
 * The small part of the C++ runtime the UI needs (03 §1). The program does
 * not link libstdc++: allocation goes through core/alloc, and a call to a
 * pure virtual function is a programming error that panics.
 *
 * On macOS the system's frameworks are C++ too, in the same process: dyld would give
 * them an executable's exported operator new as well (their caches counted as our leaks,
 * their memory in our heap). build.def links the programs there without exporting these.
 */
#include "core/alloc.h"
#include "core/assert.h"

#include <stddef.h>

void *operator new(size_t size)
{
    return core_alloc(size);
}

void *operator new[](size_t size)
{
    return core_alloc(size);
}

void operator delete(void *ptr) throw()
{
    core_free(ptr);
}

void operator delete[](void *ptr) throw()
{
    core_free(ptr);
}

/* Sized deallocation (emitted by newer compilers even in C++98 mode). */
void operator delete(void *ptr, size_t) throw()
{
    core_free(ptr);
}

void operator delete[](void *ptr, size_t) throw()
{
    core_free(ptr);
}

extern "C" void __cxa_pure_virtual(void)
{
    core_panic("pure virtual function called");
}
