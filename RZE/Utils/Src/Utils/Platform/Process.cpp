#include <Utils/Platform/Process.h>

// What Process does the same way on every platform. The rest is in Utils/Platform/<platform>/Process<platform>.cpp.
namespace Process
{
	OutputLines::OutputLines(const OutputLineSink& onOutputLine, const StopQuery& shouldStop)
		: m_onOutputLine(onOutputLine)
		, m_shouldStop(shouldStop)
	{
	}

	bool OutputLines::Append(const char* data, size_t size)
	{
		m_pending.append(data, size);

		size_t lineStart = 0;
		size_t lineEnd;
		while ((lineEnd = m_pending.find('\n', lineStart)) != std::string::npos)
		{
			Forward(lineStart, lineEnd);
			lineStart = lineEnd + 1;
			if (m_shouldStop())
			{
				m_pending.clear();
				return false;
			}
		}

		m_pending.erase(0, lineStart);
		return true;
	}

	void OutputLines::Finish()
	{
		if (!m_pending.empty())
		{
			Forward(0, m_pending.size());
		}

		m_pending.clear();
	}

	void OutputLines::Forward(size_t start, size_t end) const
	{
		while (end > start && (m_pending[end - 1] == '\r' || m_pending[end - 1] == '\n'))
		{
			--end;
		}

		m_onOutputLine(m_pending.substr(start, end - start));
	}
}
