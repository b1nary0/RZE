#include <Graphics/SaveTextureOperation.h>

#include <Graphics/TextureFile.h>

#include <Rendering/TextureReadback.h>

namespace
{
	constexpr U32 k_rgbaBytesPerTexel = 4;
}

SaveTextureOperation::SaveTextureOperation(const std::shared_ptr<Rendering::TextureReadback>& readback, const Filepath& filepath)
	// Whoever asked for the image reports on it (e.g. a thumbnail run), and nothing waits on it
	: AsyncOperation("Saving " + filepath.GetRelativePath(), EAsyncOperationFlags::Background | EAsyncOperationFlags::SubStep, EAsyncOperationKind::Saving)
	, m_filepath(filepath)
	, m_readback(readback)
{
	SetStatusText("Reading the image back from the GPU");
}

void SaveTextureOperation::OnTick(AsyncFrameBudget& budget)
{
	if (!m_readback->IsReady.load(std::memory_order_acquire))
	{
		return;
	}

	if (!m_writeJob.IsValid())
	{
		if (m_readback->BytesPerTexel != k_rgbaBytesPerTexel)
		{
			Fail("Only RGBA8 textures can be saved as PNG");
			return;
		}

		// Half way: what's left is writing the file
		SetProgress(0.5f);
		SetStatusText("Writing " + m_filepath.GetRelativePath());
		m_writeJob = PushWorkerJob(Threading::Job::Task([this]()
			{
				Rendering::TextureReadback& readback = *m_readback;

				// What a render target holds in alpha isn't meant to be seen
				for (size_t alpha = 3; alpha < readback.Data.size(); alpha += k_rgbaBytesPerTexel)
				{
					readback.Data[alpha] = 255;
				}

				m_wasWritten = TextureFile::WritePNG(m_filepath, readback.Width, readback.Height, readback.Data.data());
			}));
		return;
	}

	if (!m_writeJob.IsComplete())
	{
		return;
	}

	if (m_wasWritten)
	{
		Complete();
	}
	else
	{
		Fail("Couldn't write " + m_filepath.GetRelativePath());
	}
}
