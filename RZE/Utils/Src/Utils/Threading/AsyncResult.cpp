#include <Utils/Threading/AsyncResult.h>

#include <Utils/Threading.h>

namespace Threading
{
	//
	// AsyncContinuation
	//
	AsyncContinuation::AsyncContinuation(UniqueFunction<void()>&& function)
		: m_function(std::make_shared<UniqueFunction<void()>>(std::move(function)))
	{
		AssertExpr(IsMainThread());
	}

	AsyncContinuation::~AsyncContinuation()
	{
		Reset();
	}

	AsyncContinuation& AsyncContinuation::operator=(AsyncContinuation&& other) noexcept
	{
		AssertExpr(m_function == nullptr || IsMainThread());
		m_function = std::move(other.m_function);
		return *this;
	}

	void AsyncContinuation::Reset()
	{
		AssertExpr(m_function == nullptr || IsMainThread());
		m_function.reset();
	}

	TaskQueue::Task AsyncContinuation::MakeTask() const
	{
		return TaskQueue::Task([weakFunction = std::weak_ptr<UniqueFunction<void()>>(m_function)]()
			{
				AssertExpr(IsMainThread());

				std::shared_ptr<UniqueFunction<void()>> attached = weakFunction.lock();
				if (attached == nullptr)
				{
					// Detached since it was queued
					return;
				}

				// Moved out first, so the function can reset or replace its own handle while it runs
				UniqueFunction<void()> function = std::move(*attached);
				attached.reset();
				function();
			});
	}

	//
	// AsyncResultDetail::State
	//
	std::string AsyncResultDetail::State::GetError() const
	{
		return GetOutcome() == EAsyncOutcome::Failed ? m_error : std::string();
	}

	void AsyncResultDetail::State::Attach(const std::shared_ptr<TaskQueue>& queue, TaskQueue::Task&& task)
	{
		AssertExpr(queue != nullptr);

		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (GetOutcome() == EAsyncOutcome::Pending)
			{
				m_attachedTasks.push_back({ queue, std::move(task) });
				return;
			}
		}

		queue->Post(std::move(task));
	}

	void AsyncResultDetail::State::Resolve(EAsyncOutcome outcome, const std::string& error)
	{
		std::vector<AttachedTask> tasksToPost;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			AssertExpr(outcome != EAsyncOutcome::Pending && GetOutcome() == EAsyncOutcome::Pending);
			m_error = error;
			m_outcome.store(outcome, std::memory_order_release);
			tasksToPost.swap(m_attachedTasks);
		}

		for (AttachedTask& attached : tasksToPost)
		{
			// Refused if the queue is closed. The continuation then never runs, and its handle still owns the function.
			if (const std::shared_ptr<TaskQueue> queue = attached.Queue.lock())
			{
				queue->Post(std::move(attached.Task));
			}
		}
	}
}
