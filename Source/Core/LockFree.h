#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace grim
{
// =============================================================================
/** Raise an atomic float to at least `value` without a lock (peak meters). */
inline void atomicStoreMax (std::atomic<float>& target, float value) noexcept
{
    auto current = target.load (std::memory_order_relaxed);
    while (value > current
           && ! target.compare_exchange_weak (current, value, std::memory_order_release, std::memory_order_relaxed))
    {
    }
}

// =============================================================================
/**
    Wait-free single-producer / single-consumer triple buffer.

    The writer fills getWriteBuffer() completely and calls publish(). The reader
    calls acquireLatest() at the top of its cycle and then reads getReadBuffer().
    Neither side ever blocks; the reader always sees a complete, consistent T.

    Used for LFO shape tables: the message thread renders a new table whenever
    a breakpoint moves, the audio thread picks it up at the next block.
*/
template <typename T>
class TripleBuffer
{
public:
    TripleBuffer() = default;
    explicit TripleBuffer (const T& initial) { buffers.fill (initial); }

    // ---- writer side --------------------------------------------------------
    T& getWriteBuffer() noexcept { return buffers[(size_t) backIndex]; }

    void publish() noexcept
    {
        const auto previous = middle.exchange ((uint8_t) (backIndex | dirtyBit), std::memory_order_acq_rel);
        backIndex = (uint8_t) (previous & indexMask);
    }

    // ---- reader side --------------------------------------------------------
    /** Returns true when a newer buffer was swapped in. */
    bool acquireLatest() noexcept
    {
        if ((middle.load (std::memory_order_acquire) & dirtyBit) == 0)
            return false;

        const auto previous = middle.exchange (frontIndex, std::memory_order_acq_rel);
        frontIndex = (uint8_t) (previous & indexMask);
        return true;
    }

    const T& getReadBuffer() const noexcept { return buffers[(size_t) frontIndex]; }

private:
    static constexpr uint8_t indexMask = 0x3;
    static constexpr uint8_t dirtyBit  = 0x4;

    std::array<T, 3> buffers {};
    std::atomic<uint8_t> middle { 1 };
    uint8_t backIndex = 0;   // owned by the writer
    uint8_t frontIndex = 2;  // owned by the reader

    static_assert (std::atomic<uint8_t>::is_always_lock_free);
};

// =============================================================================
/**
    Single-producer / single-consumer ring of trivially copyable items built on
    juce::AbstractFifo. Storage is allocated once in the constructor; push and
    pop never allocate and never block. When full, push() drops what does not
    fit (the right behaviour for scope and analyser feeds).
*/
template <typename T>
class SpscRing
{
public:
    explicit SpscRing (int capacity)
        : fifo (capacity), storage ((size_t) capacity)
    {
        static_assert (std::is_trivially_copyable_v<T>);
    }

    int push (const T* items, int numItems) noexcept
    {
        const auto toWrite = juce::jmin (numItems, fifo.getFreeSpace());
        const auto scope = fifo.write (toWrite);

        if (scope.blockSize1 > 0)
            std::copy_n (items, scope.blockSize1, storage.data() + scope.startIndex1);
        if (scope.blockSize2 > 0)
            std::copy_n (items + scope.blockSize1, scope.blockSize2, storage.data() + scope.startIndex2);

        return toWrite;
    }

    int pop (T* destination, int maxItems) noexcept
    {
        const auto toRead = juce::jmin (maxItems, fifo.getNumReady());
        const auto scope = fifo.read (toRead);

        if (scope.blockSize1 > 0)
            std::copy_n (storage.data() + scope.startIndex1, scope.blockSize1, destination);
        if (scope.blockSize2 > 0)
            std::copy_n (storage.data() + scope.startIndex2, scope.blockSize2, destination + scope.blockSize1);

        return toRead;
    }

    /** Consumer-side: throw away everything but the newest `keep` items. */
    void discardAllBut (int keep) noexcept
    {
        const auto excess = fifo.getNumReady() - keep;
        if (excess > 0)
            fifo.finishedRead (excess);
    }

    int getNumReady() const noexcept { return fifo.getNumReady(); }
    int getCapacity() const noexcept { return fifo.getTotalSize(); }

private:
    juce::AbstractFifo fifo;
    std::vector<T> storage;
};
} // namespace grim
