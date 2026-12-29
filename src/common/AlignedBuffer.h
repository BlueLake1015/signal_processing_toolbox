#pragma once

#include <hwy/aligned_allocator.h>

#include <cstddef>
#include <new>

namespace xvsig {

// Memory for vector code. Grows, but does not keep its content.
template <class T>
class AlignedBuffer {
public:
    T *reserve(size_t count)
    {
        if (count > m_size) {
            m_data.reset(); // first, so that both do not exist at the same time
            m_size = 0;
            m_data = hwy::AllocateAligned<T>(count);
            if (!m_data)
                throw std::bad_alloc();
            m_size = count;
        }
        return m_data.get();
    }
    T *data() const { return m_data.get(); }
    size_t size() const { return m_size; }

private:
    hwy::AlignedFreeUniquePtr<T[]> m_data;
    size_t m_size = 0;
};

} // namespace xvsig
