#include <doctest/doctest.h>

#include <Utils/Memory/MemArena.h>
#include <Utils/Memory/MemoryUtils.h>
#include <Utils/PrimitiveDefs.h>
#include <Utils/DebugUtils/Debug.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
	constexpr size_t k_arenaSize = 64;

	std::vector<std::string> g_warnings;

	void CollectWarnings(Debug::ELogLevel level, std::string_view line)
	{
		if (level == Debug::ELogLevel::Warning)
		{
			g_warnings.emplace_back(line);
		}
	}

	// Shaped like a render command: a shared_ptr, a pointer and a size
	struct TestCommand
	{
		std::shared_ptr<int> bufferPtr;
		void* data = nullptr;
		size_t count = 0;
	};

	bool IsAligned(const void* pointer, size_t alignment)
	{
		return reinterpret_cast<std::uintptr_t>(pointer) % alignment == 0;
	}

	bool IsInside(const void* pointer, const Byte* start, size_t size)
	{
		const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(pointer);
		const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(start);
		return address >= begin && address < begin + size;
	}

	bool IsFilledWith(const Byte* memory, size_t size, Byte value)
	{
		return std::all_of(memory, memory + size, [value](Byte byte) { return byte == value; });
	}

	Byte* AllocBytes(MemArena& arena, size_t size)
	{
		return static_cast<Byte*>(arena.Alloc(size));
	}
}

TEST_CASE("Arena allocations that fit sit back to back")
{
	MemArena arena("Test arena", k_arenaSize);

	Byte* const first = AllocBytes(arena, 16);
	Byte* const second = AllocBytes(arena, 48);
	CHECK(second == first + 16);
	CHECK(arena.GetSize() == k_arenaSize);
	CHECK(arena.GetUsedBytes() == 64);
}

TEST_CASE("An allocation the arena can't fit comes from the heap, zeroed, and leaves the arena alone")
{
	MemArena arena("Test arena", k_arenaSize);

	Byte* const fitted = AllocBytes(arena, 48);
	memset(fitted, 0xAA, 48);

	Byte* const spilled = AllocBytes(arena, 32);
	REQUIRE(spilled != nullptr);
	CHECK_FALSE(IsInside(spilled, fitted, k_arenaSize));
	CHECK(IsFilledWith(spilled, 32, 0));

	memset(spilled, 0xBB, 32);
	CHECK(IsFilledWith(fitted, 48, 0xAA));

	// The spill didn't use up the arena: what's left of it still fits
	CHECK(AllocBytes(arena, 16) == fitted + 48);
}

TEST_CASE("Reset starts the arena empty, and keeps its size and peak")
{
	MemArena arena("Test arena", k_arenaSize);

	Byte* const first = AllocBytes(arena, 48);
	AllocBytes(arena, 80);
	CHECK(arena.GetUsedBytes() == 128);
	CHECK(arena.GetPeakBytes() == 128);

	arena.Reset();
	CHECK(arena.GetUsedBytes() == 0);
	CHECK(arena.GetSize() == k_arenaSize);
	CHECK(AllocBytes(arena, 48) == first);
	CHECK(arena.GetPeakBytes() == 128);
}

TEST_CASE("Reset warns once about what overflowed since the last one, by the arena's name")
{
	g_warnings.clear();
	Debug::SetLogSink(&CollectWarnings);
	{
		MemArena arena("Test arena", 1024);
		arena.Alloc(1024);
		arena.Reset();
		CHECK(g_warnings.empty());

		arena.Alloc(2048);
		arena.Alloc(3072);
		arena.Reset();
		arena.Reset();

		// Made with no buffer, so the heap is where its allocations belong
		MemArena empty;
		empty.Alloc(16);
		empty.Reset();
	}
	Debug::SetLogSink(nullptr);

#ifdef RZE_LOGGING_ENABLED
	REQUIRE(g_warnings.size() == 1);
	CHECK(g_warnings[0].find("Test arena was full: 5 KB in 2 allocations went to the heap (arena size 1 KB)") != std::string::npos);
#else
	CHECK(g_warnings.empty());
#endif
}

TEST_CASE("A command after odd-sized data is aligned for its type")
{
	MemArena arena("Test arena", 256);

	Byte* const data = AllocBytes(arena, 4 * 3);
	TestCommand* const command = arena.AllocType<TestCommand>();

	CHECK(IsAligned(command, alignof(TestCommand)));
	CHECK(reinterpret_cast<Byte*>(command) == data + MemoryUtils::AlignSize(12, alignof(TestCommand)));
}

TEST_CASE("Raw arena data is aligned for any type, and its padding counts as used")
{
	MemArena arena("Test arena", 256);

	Byte* const first = AllocBytes(arena, 3);
	Byte* const second = AllocBytes(arena, 8);

	CHECK(IsAligned(first, alignof(std::max_align_t)));
	CHECK(IsAligned(second, alignof(std::max_align_t)));
	CHECK(second == first + alignof(std::max_align_t));
	CHECK(arena.GetUsedBytes() == alignof(std::max_align_t) + 8);
}

TEST_CASE("An allocation that only its padding pushes past the end of the arena spills")
{
	MemArena arena("Test arena", k_arenaSize);

	// 60 + 4 would just fit, but aligning the 4 puts it at 64
	Byte* const fitted = AllocBytes(arena, 60);
	Byte* const spilled = AllocBytes(arena, 4);

	CHECK_FALSE(IsInside(spilled, fitted, k_arenaSize));
	CHECK(IsAligned(spilled, alignof(std::max_align_t)));
	// The spill isn't padded
	CHECK(arena.GetUsedBytes() == 64);
}

TEST_CASE("Arena allocations are zeroed, even where one before Reset wrote")
{
	MemArena arena("Test arena", k_arenaSize);

	// The buffer starts uninitialized, so only Alloc's zeroing can make this hold
	Byte* const first = AllocBytes(arena, k_arenaSize);
	CHECK(IsFilledWith(first, k_arenaSize, 0));
	memset(first, 0xCD, k_arenaSize);

	arena.Reset();
	Byte* const again = AllocBytes(arena, k_arenaSize);
	REQUIRE(again == first);
	CHECK(IsFilledWith(again, k_arenaSize, 0));
}

TEST_CASE("Swapped arenas take their allocations with them, and resetting one leaves the other's alone")
{
	MemArena producer("Test arena", k_arenaSize);
	MemArena consumer("Test arena", k_arenaSize);

	Byte* const fitted = AllocBytes(producer, 48);
	Byte* const spilled = AllocBytes(producer, 32);
	memset(fitted, 0xAA, 48);
	memset(spilled, 0xBB, 32);

	std::swap(producer, consumer);
	producer.Reset();
	memset(AllocBytes(producer, k_arenaSize), 0xCC, k_arenaSize);

	CHECK(consumer.GetUsedBytes() == 80);
	CHECK(IsFilledWith(fitted, 48, 0xAA));
	CHECK(IsFilledWith(spilled, 32, 0xBB));
}

TEST_CASE("An arena with no buffer, made that way or moved from, allocates from the heap")
{
	MemArena empty;
	MemArena movedFrom("Test arena", k_arenaSize);
	const MemArena movedTo(std::move(movedFrom));
	CHECK(movedTo.GetSize() == k_arenaSize);

	for (MemArena* const arena : { &empty, &movedFrom })
	{
		CHECK(arena->GetSize() == 0);
		Byte* const memory = AllocBytes(*arena, 16);
		REQUIRE(memory != nullptr);
		CHECK(IsFilledWith(memory, 16, 0));
		CHECK(arena->GetUsedBytes() == 16);
	}
}
