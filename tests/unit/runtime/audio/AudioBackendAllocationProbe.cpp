/** @file AudioBackendAllocationProbe.cpp
 * @brief Keep scalar nothrow backend construction inside the test executable's ordinary allocation probe.
 */

#include <cstddef>
#include <new>

// An instrumented runtime can intercept nothrow new separately. The ordinary delete
// in AllocationProbe.cpp must receive memory from its matching replacement new.
void *operator new(const std::size_t size, const std::nothrow_t &) noexcept {
    try {
        return ::operator new(size);
    } catch (...) {
        return nullptr;
    }
}

void operator delete(void *storage, const std::nothrow_t &) noexcept {
    ::operator delete(storage);
}
