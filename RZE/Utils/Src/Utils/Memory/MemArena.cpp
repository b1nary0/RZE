#include <Utils/Memory/MemArena.h>

#include <Utils/DebugUtils/Debug.h>
#include <Utils/Memory/MemoryUtils.h>

#include <algorithm>
#include <cstring>
#include <utility>

// The buffer is left uninitialized because Alloc zeroes each allocation. make_unique would zero all of it, which makes
// the OS back every page instead of only the ones that get used.
MemArena::MemArena(const char* name, size_t size)
	: m_name(name)
	, m_memory(new Byte[size])
	, m_size(size)
{
	AssertExpr(size > 0);
}

MemArena::MemArena(MemArena&& other) noexcept
	: m_name(other.m_name)
	, m_memory(std::move(other.m_memory))
	, m_size(std::exchange(other.m_size, 0))
	, m_position(std::exchange(other.m_position, 0))
	, m_peakBytes(std::exchange(other.m_peakBytes, 0))
	, m_overflow(std::move(other.m_overflow))
	, m_overflowBytes(std::exchange(other.m_overflowBytes, 0))
{
	other.m_overflow.clear();
}

MemArena& MemArena::operator=(MemArena&& other) noexcept
{
	if (this != &other)
	{
		m_name = other.m_name;
		m_memory = std::move(other.m_memory);
		m_size = std::exchange(other.m_size, 0);
		m_position = std::exchange(other.m_position, 0);
		m_peakBytes = std::exchange(other.m_peakBytes, 0);
		m_overflow = std::move(other.m_overflow);
		other.m_overflow.clear();
		m_overflowBytes = std::exchange(other.m_overflowBytes, 0);
	}
	return *this;
}

void* MemArena::Alloc(size_t size, size_t alignment)
{
	// The buffer comes from new[], which aligns for max_align_t, so an aligned offset is an aligned address
	AssertMsg(alignment <= alignof(std::max_align_t), "MemArena can't align past max_align_t");
	const size_t alignedPosition = MemoryUtils::AlignSize(m_position, alignment);

	// Written without adding to size, so a huge size can't wrap the sum
	const bool fits = alignedPosition <= m_size && size <= m_size - alignedPosition;
	if (!fits)
	{
		// Zeroed and aligned like the buffer's. It needs no padding.
		m_overflow.push_back(std::make_unique<Byte[]>(size));
		m_overflowBytes += size;
		UpdatePeak();
		return m_overflow.back().get();
	}

	Byte* const memory = m_memory.get() + alignedPosition;
	memset(memory, 0, size);
	m_position = alignedPosition + size;
	UpdatePeak();
	return memory;
}

void MemArena::Reset()
{
	// An arena with no buffer has nothing to overflow
	if (m_size > 0 && !m_overflow.empty())
	{
		RZE_LOG_WARNING_ARGS("%s was full: %zu KB in %zu allocations went to the heap (arena size %zu KB)",
			m_name, m_overflowBytes / 1024, m_overflow.size(), m_size / 1024);
	}

	m_position = 0;
	m_overflow.clear();
	m_overflowBytes = 0;
}

void MemArena::UpdatePeak()
{
	m_peakBytes = std::max(m_peakBytes, GetUsedBytes());
}
