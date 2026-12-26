#pragma once

#include <Utils/DebugUtils/Debug.h>

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

template <typename TSignature>
class UniqueFunction;

// A callable that can be moved but not copied, so it can capture things that can't be copied, and moving it never copies
// what it captured. For a function that's handed over and called once, e.g. a job. Functor is the copyable one.
//
// The callable is always on the heap, so making one allocates and moving one doesn't.
template <typename TReturn, typename... TArgs>
class UniqueFunction<TReturn(TArgs...)>
{
private:
	template <typename TFunction>
	using EnableIfCallable = std::enable_if_t<
		!std::is_same_v<std::decay_t<TFunction>, UniqueFunction>
		&& std::is_invocable_r_v<TReturn, std::decay_t<TFunction>&, TArgs...>>;

public:
	UniqueFunction() = default;
	// Implicit, so a lambda can be passed where one of these is taken
	template <typename TFunction, typename = EnableIfCallable<TFunction>>
	UniqueFunction(TFunction&& function);

	// Moving leaves other empty. noexcept, so a std::vector of these moves them when it grows.
	UniqueFunction(UniqueFunction&& other) noexcept = default;
	UniqueFunction& operator=(UniqueFunction&& other) noexcept = default;
	UniqueFunction(const UniqueFunction&) = delete;
	UniqueFunction& operator=(const UniqueFunction&) = delete;

public:
	// False if it's empty: default-constructed, or moved from
	explicit operator bool() const { return m_callable != nullptr; }

	// Asserts if it's empty
	TReturn operator()(TArgs... args);

private:
	struct ICallable
	{
		virtual ~ICallable() = default;
		virtual TReturn Call(TArgs&&... args) = 0;
	};

	template <typename TFunction>
	struct Callable final : ICallable
	{
		template <typename TSource>
		explicit Callable(TSource&& source);

		TReturn Call(TArgs&&... args) override;

		TFunction Function;
	};

private:
	std::unique_ptr<ICallable> m_callable;
};

template <typename TReturn, typename... TArgs>
template <typename TFunction, typename>
UniqueFunction<TReturn(TArgs...)>::UniqueFunction(TFunction&& function)
	: m_callable(std::make_unique<Callable<std::decay_t<TFunction>>>(std::forward<TFunction>(function)))
{
}

template <typename TReturn, typename... TArgs>
TReturn UniqueFunction<TReturn(TArgs...)>::operator()(TArgs... args)
{
	AssertMsg(m_callable != nullptr, "Calling an empty UniqueFunction");
	return m_callable->Call(std::forward<TArgs>(args)...);
}

template <typename TReturn, typename... TArgs>
template <typename TFunction>
template <typename TSource>
UniqueFunction<TReturn(TArgs...)>::Callable<TFunction>::Callable(TSource&& source)
	: Function(std::forward<TSource>(source))
{
}

template <typename TReturn, typename... TArgs>
template <typename TFunction>
TReturn UniqueFunction<TReturn(TArgs...)>::Callable<TFunction>::Call(TArgs&&... args)
{
	if constexpr (std::is_void_v<TReturn>)
	{
		// The function may return something, which is ignored
		std::invoke(Function, std::forward<TArgs>(args)...);
	}
	else
	{
		return std::invoke(Function, std::forward<TArgs>(args)...);
	}
}
