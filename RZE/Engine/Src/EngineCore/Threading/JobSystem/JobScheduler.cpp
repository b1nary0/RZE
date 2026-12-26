#include <EngineCore/Threading/JobSystem/JobScheduler.h>

#include <Utils/DebugUtils/Debug.h>

#include <algorithm>
#include <iterator>

namespace Threading
{
	JobScheduler::JobScheduler()
	{
	}

	JobScheduler::~JobScheduler()
	{
		AssertExpr(std::none_of(std::begin(m_workerThreads), std::end(m_workerThreads),
			[](const WorkerThread& worker) { return worker.IsRunning(); }));
	}

	void JobScheduler::Initialize(U32 workerCount)
	{
		const U32 hardwareThreadCount = std::thread::hardware_concurrency();
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_isInitialized)
			{
				return;
			}

			m_isInitialized = true;
			m_isShuttingDown = false;
			m_workerCount = workerCount == 0
				? ComputeWorkerCount(hardwareThreadCount)
				: std::clamp(workerCount, k_fewestWorkerCount, k_maxWorkerCount);
		}

		RZE_LOG_ARGS("Job system started: %u workers for %u hardware threads", m_workerCount, hardwareThreadCount);

		for (U32 i = 0; i < m_workerCount; ++i)
		{
			m_workerThreads[i].Start(*this);
		}
	}

	void JobScheduler::ShutDown()
	{
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (!m_isInitialized)
			{
				return;
			}

			m_isShuttingDown = true;

			for (std::queue<Job>* queue : { &m_jobQueue, &m_backgroundJobQueue })
			{
				while (!queue->empty())
				{
					queue->front().Abandon();
					queue->pop();
				}
			}
		}

		m_jobAvailableCV.notify_all();

		for (U32 i = 0; i < m_workerCount; ++i)
		{
			m_workerThreads[i].Join();
		}

		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_isInitialized = false;
		}

		m_jobCompletedCV.notify_all();
	}

	JobHandle JobScheduler::PushJob(Job::Task&& task, EJobLane lane)
	{
		std::shared_ptr<JobState> state = std::make_shared<JobState>();
		Job job(std::move(task), state);

		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_isShuttingDown || !m_isInitialized)
			{
				RZE_LOG_WARNING("JobScheduler::PushJob called while the scheduler is not running. Job abandoned.");
				job.Abandon();
				return JobHandle(state);
			}

			(lane == EJobLane::Background ? m_backgroundJobQueue : m_jobQueue).emplace(std::move(job));
		}

		m_jobAvailableCV.notify_one();
		return JobHandle(state);
	}

	void JobScheduler::Wait(const JobHandle& handle)
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_jobCompletedCV.wait(lock, [&handle]() { return handle.IsComplete(); });
	}

	void JobScheduler::WaitForIdle()
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_jobCompletedCV.wait(lock, [this]() { return m_jobQueue.empty() && m_backgroundJobQueue.empty() && m_activeJobCount == 0; });
	}

	size_t JobScheduler::GetQueueSize() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_jobQueue.size() + m_backgroundJobQueue.size();
	}

	U32 JobScheduler::ComputeWorkerCount(U32 hardwareThreadCount)
	{
		constexpr U32 k_reservedCount = static_cast<U32>(EDedicatedThread::Count) + k_spareThreadCount;
		const U32 availableCount = hardwareThreadCount > k_reservedCount ? hardwareThreadCount - k_reservedCount : 0;
		return std::clamp(availableCount, k_minWorkerCount, k_maxWorkerCount);
	}

	bool JobScheduler::WaitForJob(Job& outJob, EJobLane& outLane)
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_jobAvailableCV.wait(lock, [this]() { return m_isShuttingDown || !m_jobQueue.empty() || CanStartBackgroundJob(); });

		if (m_isShuttingDown)
		{
			return false;
		}

		// Foreground first
		if (!m_jobQueue.empty())
		{
			outJob = std::move(m_jobQueue.front());
			m_jobQueue.pop();
			outLane = EJobLane::Foreground;
		}
		else
		{
			outJob = std::move(m_backgroundJobQueue.front());
			m_backgroundJobQueue.pop();
			outLane = EJobLane::Background;
			++m_activeBackgroundJobCount;
		}
		++m_activeJobCount;

		return true;
	}

	void JobScheduler::OnJobFinished(EJobLane lane)
	{
		bool hasFreedBackgroundWorker = false;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			AssertExpr(m_activeJobCount > 0);
			--m_activeJobCount;

			if (lane == EJobLane::Background)
			{
				AssertExpr(m_activeBackgroundJobCount > 0);
				--m_activeBackgroundJobCount;
				hasFreedBackgroundWorker = !m_backgroundJobQueue.empty();
			}
		}

		m_jobCompletedCV.notify_all();
		// A worker that woke for a queued background job while the lane was full went back to sleep
		if (hasFreedBackgroundWorker)
		{
			m_jobAvailableCV.notify_one();
		}
	}

	bool JobScheduler::CanStartBackgroundJob() const
	{
		return !m_backgroundJobQueue.empty() && m_activeBackgroundJobCount < GetMaxActiveBackgroundJobs();
	}
}
