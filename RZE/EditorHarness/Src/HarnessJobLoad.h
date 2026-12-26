#pragma once

#include <EngineCore/Threading/JobSystem/JobScheduler.h>

#include <Utils/Platform/Filepath.h>
#include <Utils/PrimitiveDefs.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace EditorHarness
{
	// Keeps the job system's workers busy for a while, to see how the engine's other threads do beside them. Each job
	// decodes an image as loading a texture does (Texture2D::LoadCPU) and drops it, so nothing is uploaded. Jobs queue
	// the next ones themselves, so the load stays the same however slowly the main thread runs.
	class HarnessJobLoad
	{
	public:
		struct Result
		{
			U32 JobCount = 0;
			// Of JobCount, those whose image couldn't be decoded
			U32 FailedCount = 0;
			// From Start until the last job finished
			double Seconds = 0.0;
		};

		// id is the command's, for its answer. images can't be empty.
		HarnessJobLoad(int64_t id, std::vector<Filepath>&& images);
		// Jobs still running finish, and queue no more
		~HarnessJobLoad();

		HarnessJobLoad(const HarnessJobLoad&) = delete;
		HarnessJobLoad& operator=(const HarnessJobLoad&) = delete;

		// Queues enough jobs to keep every worker busy. Each queues another as it ends, until seconds have passed.
		void Start(double seconds, Threading::EJobLane lane);

		// Whether the time has passed and every job has ended
		bool IsFinished() const;
		// Once finished
		Result GetResult() const;
		int64_t GetID() const { return m_id; }

	private:
		// What the jobs share. They hold it too, so it outlives this if a job is still running.
		struct Shared;
		static void PushJob(const std::shared_ptr<Shared>& shared);
		static void RunJob(const std::shared_ptr<Shared>& shared);

	private:
		int64_t m_id;
		std::shared_ptr<Shared> m_shared;
	};
}
