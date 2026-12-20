#include <Services/VersionCheck.h>

#include <RZE.h>

#include <EngineCore/Async/AsyncOperationManager.h>
#include <EngineCore/Async/JobAsyncOperation.h>

namespace Editor
{
	void VersionCheck::Start()
	{
		if (m_operation != nullptr && !m_operation->IsFinished())
		{
			return;
		}

		// Written on the worker, read on the main thread once the operation has finished
		const std::shared_ptr<VersionReport> result = std::make_shared<VersionReport>();
		JobAsyncOperation::WorkFunction work([result](AsyncWorkerContext& context) -> bool
			{
				context.SetStatusText("Looking for a newer version...");
				*result = VersionSource::Query(context.GetCancellationToken());
				// Not finding out isn't the task failing: the title bar says why
				return true;
			});

		m_operation = std::make_shared<JobAsyncOperation>("Check for a Newer Version", EAsyncOperationFlags::Background, work);
		// Not called if the engine shuts down first, so this is still here when it is
		m_operation->SetOnCompleted(AsyncOperation::CompletionCallback([this, result](const AsyncOperation& operation)
			{
				if (operation.Succeeded())
				{
					Finish(*result);
					return;
				}

				VersionReport stopped;
				stopped.FailureReason = "The check was stopped";
				Finish(stopped);
			}));

		m_status = EVersionStatus::Checking;
		RZE().GetAsyncOperationManager().Start(m_operation);
	}

	bool VersionCheck::IsUpstreamNewer() const
	{
		return m_report.FailureReason.empty() && Version::GetNumber() < m_report.Upstream;
	}

	bool VersionCheck::IsLocalNewer() const
	{
		return m_report.bHasLocal && Version::GetNumber() < m_report.Local;
	}

	void VersionCheck::Finish(const VersionReport& report)
	{
		m_report = report;
		if (!m_report.FailureReason.empty())
		{
			m_status = EVersionStatus::CheckFailed;
		}
		else if (IsUpstreamNewer() || IsLocalNewer())
		{
			m_status = EVersionStatus::UpdateAvailable;
		}
		else
		{
			m_status = EVersionStatus::UpToDate;
		}
	}
}
