#include <doctest/doctest.h>

#include <Utils/UniqueFunction.h>

#include <memory>
#include <string>
#include <type_traits>
#include <vector>

static_assert(!std::is_copy_constructible_v<UniqueFunction<void()>>);
static_assert(!std::is_copy_assignable_v<UniqueFunction<void()>>);
// Otherwise a std::vector couldn't move them safely when it grows
static_assert(std::is_nothrow_move_constructible_v<UniqueFunction<void()>>);
static_assert(std::is_nothrow_move_assignable_v<UniqueFunction<void()>>);
// Only made from something it can call
static_assert(!std::is_constructible_v<UniqueFunction<void()>, int>);
static_assert(!std::is_constructible_v<UniqueFunction<void(int)>, void(*)(std::string)>);

TEST_CASE("A UniqueFunction calls a function that captured something that can't be copied")
{
	std::unique_ptr<int> captured = std::make_unique<int>(40);
	UniqueFunction<int(int)> add([captured = std::move(captured)](int amount) { return *captured + amount; });

	CHECK(add(2) == 42);
	CHECK(add(3) == 43);
}

TEST_CASE("Moving a UniqueFunction leaves the old one empty, and assigning over one destroys what it captured")
{
	const std::shared_ptr<int> first = std::make_shared<int>(1);
	const std::shared_ptr<int> second = std::make_shared<int>(2);
	UniqueFunction<int()> source([first]() { return *first; });
	UniqueFunction<int()> target([second]() { return *second; });
	CHECK(second.use_count() == 2);

	target = std::move(source);
	CHECK_FALSE(static_cast<bool>(source));
	CHECK(second.use_count() == 1);
	CHECK(first.use_count() == 2);
	CHECK(target() == 1);

	UniqueFunction<int()> constructed(std::move(target));
	CHECK_FALSE(static_cast<bool>(target));
	CHECK(static_cast<bool>(constructed));
	CHECK(constructed() == 1);

	constructed = UniqueFunction<int()>();
	CHECK_FALSE(static_cast<bool>(constructed));
	CHECK(first.use_count() == 1);
}

TEST_CASE("A UniqueFunction passes references and move-only arguments through, and may drop what the function returns")
{
	UniqueFunction<void(int&)> increment([](int& value) { return ++value; });
	int value = 1;
	increment(value);
	CHECK(value == 2);

	UniqueFunction<std::unique_ptr<int>(std::unique_ptr<int>)> passThrough([](std::unique_ptr<int> passed) { return passed; });
	const std::unique_ptr<int> returned = passThrough(std::make_unique<int>(7));
	REQUIRE(returned != nullptr);
	CHECK(*returned == 7);
}
