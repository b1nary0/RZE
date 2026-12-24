#include <EngineCore/Async/AsyncFrameBudget.h>

#include <algorithm>

AsyncFrameBudget::AsyncFrameBudget(double timeBudgetMS, size_t uploadBudgetBytes, bool isIdle)
	: m_timeBudgetMS(timeBudgetMS)
	, m_uploadBytesRemaining(uploadBudgetBytes)
	, m_isIdle(isIdle)
{
	m_timer.Start();
}

bool AsyncFrameBudget::IsExhausted() const
{
	return m_hasConsumedWork && (m_uploadBytesRemaining == 0 || GetElapsedMS() >= m_timeBudgetMS);
}

bool AsyncFrameBudget::TryConsume(const ResourceFinalizeCost& cost)
{
	if (m_hasConsumedWork)
	{
		if (GetElapsedMS() >= m_timeBudgetMS || cost.UploadBytes > m_uploadBytesRemaining)
		{
			return false;
		}
	}

	const size_t uploadBytes = std::min(cost.UploadBytes, m_uploadBytesRemaining);
	m_uploadBytesRemaining -= uploadBytes;
	m_uploadBytesConsumed += uploadBytes;
	m_hasConsumedWork = true;

	return true;
}

double AsyncFrameBudget::GetElapsedMS() const
{
	return m_timer.GetElapsedMS<double>();
}
