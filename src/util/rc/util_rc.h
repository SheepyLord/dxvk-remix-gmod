#pragma once

#include <atomic>

namespace dxvk {
  
  /**
   * \brief Reference-counted object
   */
  class RcObject {
    
  public:
    
    /**
     * \brief Increments reference count
     * \returns New reference count
     */
    uint32_t incRef() {
      return ++m_refCount;
    }
    
    /**
     * \brief Decrements reference count
     * \returns New reference count
     */
    uint32_t decRef() {
      return --m_refCount;
    }

    // NV-DXVK start: Check whether a published mapping still has a reader holding a reference.
    uint32_t refCount() const { return m_refCount.load(std::memory_order_acquire); }
    // NV-DXVK end
    
  private:
    
    std::atomic<uint32_t> m_refCount = { 0u };
    
  };
  
}