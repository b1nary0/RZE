#pragma once

#include <Utils/DebugUtils/Debug.h>
#include <Utils/PrimitiveDefs.h>
#include <Utils/Threading/TaskQueue.h>
#include <Utils/UniqueFunction.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// The result of work that finishes later, e.g. on a worker thread. The code doing the work holds an AsyncResultWriter
// and resolves it once: it succeeded, failed or was cancelled. Everyone waiting holds an AsyncResult, and asks to be
// called on the main thread when it resolves (Then) or checks it (IsResolved).
namespace Threading
{
	enum class EAsyncOutcome : U8
	{
		// Not resolved yet
		Pending,
		Succeeded,
		Failed,
		// Stopped, or dropped before it could finish
		Cancelled
	};

	// Keeps a continuation (AsyncResult::Then) attached. Once it's destroyed or Reset, the continuation won't run, even
	// if it was already queued. Main thread only.
	//
	// This is the only owner of the function, so what the function captured is always destroyed on the main thread: when
	// it has run, or with this handle. The function mustn't own this handle, e.g. by capturing a shared_ptr to the
	// object that holds it: if it never ran, neither would ever be destroyed.
	class AsyncContinuation
	{
	public:
		// Attached to nothing
		AsyncContinuation() = default;
		explicit AsyncContinuation(UniqueFunction<void()>&& function);
		~AsyncContinuation();

		AsyncContinuation(AsyncContinuation&& other) noexcept = default;
		// Detaches what this one held
		AsyncContinuation& operator=(AsyncContinuation&& other) noexcept;
		AsyncContinuation(const AsyncContinuation&) = delete;
		AsyncContinuation& operator=(const AsyncContinuation&) = delete;

	public:
		// Detaches the continuation and destroys what it captured. Safe to call from the continuation itself.
		void Reset();

		// A task that calls the function, if this handle still holds it by then. The task doesn't keep the function
		// alive, so any thread can hold it or drop it, but only the main thread can run it.
		TaskQueue::Task MakeTask() const;

	private:
		// Empty once it has run
		std::shared_ptr<UniqueFunction<void()>> m_function;
	};

	namespace AsyncResultDetail
	{
		// What every result has, whatever its value's type. Safe to use from any thread.
		class State
		{
		public:
			// Once this isn't Pending, it doesn't change, and the value and error can be read without a lock
			EAsyncOutcome GetOutcome() const { return m_outcome.load(std::memory_order_acquire); }
			std::string GetError() const;

			// Posts the task to queue once this resolves, or now if it has
			void Attach(const std::shared_ptr<TaskQueue>& queue, TaskQueue::Task&& task);

			// Stores the outcome, then posts the attached tasks in order. Only while Pending.
			void Resolve(EAsyncOutcome outcome, const std::string& error = std::string());

		private:
			struct AttachedTask
			{
				// Weak, as whoever attached it may be gone by the time this resolves
				std::weak_ptr<TaskQueue> Queue;
				TaskQueue::Task Task;
			};

		private:
			std::mutex m_mutex;
			std::vector<AttachedTask> m_attachedTasks;
			std::string m_error;
			// Set last when resolving, as it's what says the rest can be read
			std::atomic<EAsyncOutcome> m_outcome{ EAsyncOutcome::Pending };
		};

		// What's stored for a result of type T: nothing for void
		template <typename T>
		using Value = std::conditional_t<std::is_void_v<T>, std::monostate, T>;

		// Shared by a writer and every reader of its result
		template <typename T>
		struct Shared
		{
			AsyncResultDetail::State State;
			// Set before State resolves as Succeeded, and emptied by TakeValue
			std::optional<Value<T>> StoredValue;
		};
	}

	// The reading side. Copies refer to the same result. Queries are safe from any thread. The value is destroyed with
	// the last reader or writer, on whichever thread that is.
	template <typename T>
	class AsyncResult
	{
	public:
		// Has no work behind it, so it never resolves (IsValid)
		AsyncResult() = default;
		// From AsyncResultWriter::GetResult
		explicit AsyncResult(const std::shared_ptr<AsyncResultDetail::Shared<T>>& shared);

	public:
		bool IsValid() const { return m_shared != nullptr; }
		EAsyncOutcome GetOutcome() const;
		// It succeeded, failed or was cancelled. An empty one (IsValid) isn't resolved.
		bool IsResolved() const { return GetOutcome() != EAsyncOutcome::Pending; }
		bool Succeeded() const { return GetOutcome() == EAsyncOutcome::Succeeded; }

		// Why it failed. Empty unless it did.
		std::string GetError() const;

		// Only once it has succeeded: otherwise it asserts, then throws. Valid for as long as this or another reader is
		// kept.
		const AsyncResultDetail::Value<T>& GetValue() const;

		// Moves the value out. Only once it has succeeded, only once (as GetValue), and only when nobody else reads it.
		T TakeValue();

		// Main thread only. Calls function(result) from queue, on the main thread, once this resolves, whatever the
		// outcome. It's never called from inside Then: if this has already resolved, it runs the next time the queue
		// does. Functions attached before it resolves run in the order they were attached, if they share a queue.
		//
		// It doesn't run if the returned handle is gone by then, or if the queue is closed or gone before it runs.
		// The queue's owner closes the queue before letting go of it, as the thread that resolves this may be the last
		// to hold it.
		template <typename TFunction>
		[[nodiscard]] AsyncContinuation Then(const std::shared_ptr<TaskQueue>& queue, TFunction&& function) const;

	private:
		std::shared_ptr<AsyncResultDetail::Shared<T>> m_shared;
	};

	// The producing side. Resolves its result once. A second time asserts and changes nothing. If it's destroyed first,
	// the result is Cancelled, so work that's dropped never leaves anyone waiting. Resolving never calls a
	// continuation, it only queues them. Any thread can use a writer, but only one at a time.
	template <typename T>
	class AsyncResultWriter
	{
	public:
		AsyncResultWriter();
		~AsyncResultWriter();

		// Moving leaves other with no result: it can only be destroyed or assigned to
		AsyncResultWriter(AsyncResultWriter&& other) noexcept = default;
		// Cancels the result this one had, if it hasn't resolved
		AsyncResultWriter& operator=(AsyncResultWriter&& other) noexcept;
		AsyncResultWriter(const AsyncResultWriter&) = delete;
		AsyncResultWriter& operator=(const AsyncResultWriter&) = delete;

	public:
		AsyncResult<T> GetResult() const { return AsyncResult<T>(m_shared); }

		void Succeed(AsyncResultDetail::Value<T>&& value);
		// For AsyncResultWriter<void>
		void Succeed();
		void Fail(const std::string& error);
		void Cancel();

	private:
		// Asserts if it can't resolve
		bool CheckCanResolve() const;
		void CancelIfPending();

	private:
		std::shared_ptr<AsyncResultDetail::Shared<T>> m_shared;
	};

	//
	// AsyncResult
	//
	template <typename T>
	AsyncResult<T>::AsyncResult(const std::shared_ptr<AsyncResultDetail::Shared<T>>& shared)
		: m_shared(shared)
	{
	}

	template <typename T>
	EAsyncOutcome AsyncResult<T>::GetOutcome() const
	{
		return m_shared != nullptr ? m_shared->State.GetOutcome() : EAsyncOutcome::Pending;
	}

	template <typename T>
	std::string AsyncResult<T>::GetError() const
	{
		return m_shared != nullptr ? m_shared->State.GetError() : std::string();
	}

	template <typename T>
	const AsyncResultDetail::Value<T>& AsyncResult<T>::GetValue() const
	{
		static_assert(!std::is_void_v<T>, "An AsyncResult<void> has no value");
		AssertMsg(Succeeded() && m_shared->StoredValue.has_value(),
			"GetValue: the result hasn't succeeded, or its value was taken");
		return m_shared->StoredValue.value();
	}

	template <typename T>
	T AsyncResult<T>::TakeValue()
	{
		static_assert(!std::is_void_v<T>, "An AsyncResult<void> has no value");
		AssertMsg(Succeeded() && m_shared->StoredValue.has_value(),
			"TakeValue: the result hasn't succeeded, or its value was already taken");
		T value = std::move(m_shared->StoredValue.value());
		m_shared->StoredValue.reset();
		return value;
	}

	template <typename T>
	template <typename TFunction>
	AsyncContinuation AsyncResult<T>::Then(const std::shared_ptr<TaskQueue>& queue, TFunction&& function) const
	{
		if (!IsValid())
		{
			AssertMsg(false, "Then: an empty result never resolves");
			return AsyncContinuation();
		}

		// Named first: as one statement, GCC takes it for a function declaration
		UniqueFunction<void()> callWithResult(
			[result = *this, function = std::decay_t<TFunction>(std::forward<TFunction>(function))]() mutable
			{
				function(result);
			});
		AsyncContinuation continuation(std::move(callWithResult));
		m_shared->State.Attach(queue, continuation.MakeTask());
		return continuation;
	}

	//
	// AsyncResultWriter
	//
	template <typename T>
	AsyncResultWriter<T>::AsyncResultWriter()
		: m_shared(std::make_shared<AsyncResultDetail::Shared<T>>())
	{
	}

	template <typename T>
	AsyncResultWriter<T>::~AsyncResultWriter()
	{
		CancelIfPending();
	}

	template <typename T>
	AsyncResultWriter<T>& AsyncResultWriter<T>::operator=(AsyncResultWriter&& other) noexcept
	{
		if (this != &other)
		{
			CancelIfPending();
			m_shared = std::move(other.m_shared);
		}
		return *this;
	}

	template <typename T>
	void AsyncResultWriter<T>::Succeed(AsyncResultDetail::Value<T>&& value)
	{
		if (CheckCanResolve())
		{
			m_shared->StoredValue.emplace(std::move(value));
			m_shared->State.Resolve(EAsyncOutcome::Succeeded);
		}
	}

	template <typename T>
	void AsyncResultWriter<T>::Succeed()
	{
		static_assert(std::is_void_v<T>, "Succeed needs a value, unless the result is an AsyncResult<void>");
		if (CheckCanResolve())
		{
			m_shared->State.Resolve(EAsyncOutcome::Succeeded);
		}
	}

	template <typename T>
	void AsyncResultWriter<T>::Fail(const std::string& error)
	{
		if (CheckCanResolve())
		{
			m_shared->State.Resolve(EAsyncOutcome::Failed, error);
		}
	}

	template <typename T>
	void AsyncResultWriter<T>::Cancel()
	{
		if (CheckCanResolve())
		{
			m_shared->State.Resolve(EAsyncOutcome::Cancelled);
		}
	}

	template <typename T>
	bool AsyncResultWriter<T>::CheckCanResolve() const
	{
		const bool canResolve = m_shared != nullptr && m_shared->State.GetOutcome() == EAsyncOutcome::Pending;
		AssertMsg(canResolve, "The result has already resolved, or its writer was moved from");
		return canResolve;
	}

	template <typename T>
	void AsyncResultWriter<T>::CancelIfPending()
	{
		if (m_shared != nullptr && m_shared->State.GetOutcome() == EAsyncOutcome::Pending)
		{
			m_shared->State.Resolve(EAsyncOutcome::Cancelled);
		}
	}
}
