#pragma once

#include <queue>

#include <EngineCore/Threading/Threading.h>
#include <EngineCore/Threading/JobSystem/Job.h>
#include <EngineCore/Threading/JobSystem/WorkerThread.h>

#include <Utils/PrimitiveDefs.h>

namespace Threading
{
	enum class EJobLane : U8
	{
		// Work someone is waiting on, e.g. loading the scene being opened
		Foreground,
		// Work nobody is waiting on, e.g. rendering thumbnails. A worker only takes it when no foreground job is
		// queued, and it runs on at most half the workers at once, so it leaves room for foreground jobs.
		Background
	};

	// The threads that run as long as the engine does and shouldn't have to wait for a hardware thread. The job system
	// leaves one for each when it sizes its worker pool (JobScheduler::ComputeWorkerCount), so add a new one here.
	enum class EDedicatedThread : U8
	{
		Main,
		Render,

		Count
	};

	class JobScheduler
	{
		friend class WorkerThread;

	public:
		static constexpr U32 k_minWorkerCount = 4;
		// Decoding a scene's textures gains little from more
		static constexpr U32 k_maxWorkerCount = 16;
		// Hardware threads left for the OS, the graphics driver and other programs
		static constexpr U32 k_spareThreadCount = 1;
		// The fewest Initialize can be asked for. Background jobs get half the workers, so one worker would run none.
		static constexpr U32 k_fewestWorkerCount = 2;
		static_assert(k_minWorkerCount >= k_fewestWorkerCount, "The machine's own worker count must be one Initialize allows");

	public:
		JobScheduler();
		~JobScheduler();

	public:
		static JobScheduler& Get()
		{
			static JobScheduler jobScheduler;
			return jobScheduler;
		}

	public:
		// Starts workerCount workers, limited to k_fewestWorkerCount at least and k_maxWorkerCount at most. Zero starts as
		// many as this machine has room for (ComputeWorkerCount).
		void Initialize(U32 workerCount = 0);

		// Jobs still sitting in the queue are abandoned (never run), in-flight jobs are allowed to finish,
		// then all worker threads are joined.
		void ShutDown();

	public:
		// Safe to call from any thread. The returned handle can be ignored for fire-and-forget work.
		JobHandle PushJob(Job::Task&& task, EJobLane lane = EJobLane::Foreground);

		// Blocks the calling thread until the job has completed. Do not call from a worker thread
		// on a job that may be queued behind the caller.
		void Wait(const JobHandle& handle);

		// Blocks the calling thread until both queues are empty and no job is executing.
		void WaitForIdle();

		// Jobs waiting in both lanes
		size_t GetQueueSize() const;

		// How many workers to run on a machine with this many hardware threads. Each dedicated thread
		// (EDedicatedThread) keeps one, k_spareThreadCount stay free, and the workers get the rest. The result is
		// always from k_minWorkerCount to k_maxWorkerCount. Pass 0 if the number is unknown.
		static U32 ComputeWorkerCount(U32 hardwareThreadCount);

		// Zero until Initialize
		U32 GetWorkerCount() const { return m_workerCount; }
		// Background jobs run on at most this many workers at once: half of them
		U32 GetMaxActiveBackgroundJobs() const { return m_workerCount / 2; }

	private:
		// Called by worker threads. Blocks until a job is available; returns false when the worker should exit.
		bool WaitForJob(Job& outJob, EJobLane& outLane);
		void OnJobFinished(EJobLane lane);

		// m_mutex must be held
		bool CanStartBackgroundJob() const;

	private:
		mutable std::mutex m_mutex;
		std::condition_variable m_jobAvailableCV;
		std::condition_variable m_jobCompletedCV;

		std::queue<Job> m_jobQueue;
		std::queue<Job> m_backgroundJobQueue;
		U32 m_activeJobCount = 0;
		U32 m_activeBackgroundJobCount = 0;

		bool m_isInitialized = false;
		bool m_isShuttingDown = false;

		// Set by Initialize, before the workers start
		U32 m_workerCount = 0;
		// The first m_workerCount run
		WorkerThread m_workerThreads[k_maxWorkerCount];
	};
}
