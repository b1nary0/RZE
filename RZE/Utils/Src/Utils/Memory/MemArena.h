#pragma once

#include <Utils/PrimitiveDefs.h>

#include <cstddef>
#include <memory>
#include <new>
#include <vector>

// A linear arena, for memory that's all freed together, such as a frame's. Allocations come one after another from a
// single buffer. Reset() frees them all at once.
//
// Allocations that don't fit in the buffer come from the heap instead. Reset() logs a warning when that happened.
//
// It has no lock, so only one thread may use it at a time. Moving or swapping arenas doesn't move their allocations.
class MemArena
{
public:
	// Has no buffer. Every allocation comes from the heap, and Reset() doesn't warn about it.
	MemArena() = default;
	// name identifies the arena in the log. It isn't copied, so pass a literal or something that outlives the arena.
	MemArena(const char* name, size_t size);
	~MemArena() = default;

	MemArena(const MemArena&) = delete;
	MemArena& operator=(const MemArena&) = delete;

	// other is left with no buffer
	MemArena(MemArena&& other) noexcept;
	MemArena& operator=(MemArena&& other) noexcept;

public:
	// Returns zeroed memory that lasts until Reset(). The default alignment suits any type and is also the maximum.
	void* Alloc(size_t size, size_t alignment = alignof(std::max_align_t));

	// Makes a TAlloc in the arena. Reset() doesn't call its destructor, so the caller must if the type needs it.
	template <typename TAlloc>
	TAlloc* AllocType();

	// Frees every allocation. Logs a warning if any of them came from the heap.
	void Reset();

	size_t GetSize() const { return m_size; }
	// How much was allocated since Reset(). This can be more than GetSize() because it includes what came from the heap.
	size_t GetUsedBytes() const { return m_position + m_overflowBytes; }
	// The highest GetUsedBytes() has been. Reset() doesn't clear it.
	size_t GetPeakBytes() const { return m_peakBytes; }

private:
	void UpdatePeak();

private:
	const char* m_name = "";
	std::unique_ptr<Byte[]> m_memory;
	size_t m_size = 0;
	// Where the next allocation goes, before its padding
	size_t m_position = 0;
	size_t m_peakBytes = 0;

	// Allocations since Reset() that didn't fit in the buffer
	std::vector<std::unique_ptr<Byte[]>> m_overflow;
	size_t m_overflowBytes = 0;
};

template <typename TAlloc>
TAlloc* MemArena::AllocType()
{
	static_assert(alignof(TAlloc) <= alignof(std::max_align_t), "MemArena can't allocate over-aligned types");
	return new (Alloc(sizeof(TAlloc), alignof(TAlloc))) TAlloc();
}
