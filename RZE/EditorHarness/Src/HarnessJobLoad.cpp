#include <HarnessJobLoad.h>

#include <Graphics/Texture2D.h>

#include <Utils/DebugUtils/Debug.h>

#include <atomic>
#include <chrono>

namespace EditorHarness
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		// Jobs in flight for each worker: one running and one queued, so a worker never waits for the next
		constexpr U32 k_jobsPerWorker = 2;
	}

	struct HarnessJobLoad::Shared
	{
		// Set before the first job starts
		std::vector<Filepath> Images;
		Threading::EJobLane Lane = Threading::EJobLane::Foreground;
		Clock::time_point StartTime;
		Clock::time_point EndTime;

		std::atomic<bool> IsStopRequested{ false };
		std::atomic<U32> NextImage{ 0 };
		std::atomic<U32> JobCount{ 0 };
		std::atomic<U32> FailedCount{ 0 };
		// Jobs running or queued. The one that takes it to zero writes Seconds, then sets IsFinished.
		std::atomic<U32> InFlightCount{ 0 };
		double Seconds = 0.0;
		std::atomic<bool> IsFinished{ false };
	};

	HarnessJobLoad::HarnessJobLoad(int64_t id, std::vector<Filepath>&& images)
		: m_id(id)
		, m_shared(std::make_shared<Shared>())
	{
		AssertExpr(!images.empty());
		m_shared->Images = std::move(images);
	}

	HarnessJobLoad::~HarnessJobLoad()
	{
		m_shared->IsStopRequested = true;
	}

	void HarnessJobLoad::Start(double seconds, Threading::EJobLane lane)
	{
		m_shared->Lane = lane;
		m_shared->StartTime = Clock::now();
		const std::chrono::duration<double> length(seconds);
		m_shared->EndTime = m_shared->StartTime + std::chrono::duration_cast<Clock::duration>(length);

		const U32 jobCount = Threading::JobScheduler::Get().GetWorkerCount() * k_jobsPerWorker;
		// Before the first job can end, or it could take the count to zero with others still to come
		m_shared->InFlightCount = jobCount;
		for (U32 jobIndex = 0; jobIndex < jobCount; ++jobIndex)
		{
			PushJob(m_shared);
		}
	}

	bool HarnessJobLoad::IsFinished() const
	{
		return m_shared->IsFinished;
	}

	HarnessJobLoad::Result HarnessJobLoad::GetResult() const
	{
		AssertExpr(IsFinished());
		Result result;
		result.JobCount = m_shared->JobCount;
		result.FailedCount = m_shared->FailedCount;
		result.Seconds = m_shared->Seconds;
		return result;
	}

	void HarnessJobLoad::PushJob(const std::shared_ptr<Shared>& shared)
	{
		Threading::JobScheduler::Get().PushJob(Threading::Job::Task([shared]() { RunJob(shared); }), shared->Lane);
	}

	void HarnessJobLoad::RunJob(const std::shared_ptr<Shared>& shared)
	{
		const Filepath& image = shared->Images[shared->NextImage++ % shared->Images.size()];
		{
			// Its texels go with it, undrawn
			Texture2D texture;
			if (!texture.LoadCPU(image))
			{
				++shared->FailedCount;
			}
		}
		++shared->JobCount;

		if (!shared->IsStopRequested && Clock::now() < shared->EndTime)
		{
			PushJob(shared);
		}
		else if (--shared->InFlightCount == 0)
		{
			shared->Seconds = std::chrono::duration<double>(Clock::now() - shared->StartTime).count();
			shared->IsFinished = true;
		}
	}
}
