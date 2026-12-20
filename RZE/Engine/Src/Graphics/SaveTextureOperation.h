#pragma once

#include <EngineCore/Async/AsyncOperation.h>

#include <Utils/Platform/Filepath.h>

#include <memory>

namespace Rendering
{
	struct TextureReadback;
}

// Waits for a texture's readback, then writes it as an opaque PNG on a worker. Whoever makes it has already asked for
// the readback (TextureFile::SaveToPNG does both). It fails if the texture isn't RGBA8 or the file can't be written.
class SaveTextureOperation final : public AsyncOperation
{
public:
	SaveTextureOperation(const std::shared_ptr<Rendering::TextureReadback>& readback, const Filepath& filepath);

protected:
	void OnStart() override {}
	void OnTick(AsyncFrameBudget& budget) override;

private:
	Filepath m_filepath;
	std::shared_ptr<Rendering::TextureReadback> m_readback;
	Threading::JobHandle m_writeJob;
	// Written by the worker, read on the main thread once m_writeJob is complete
	bool m_wasWritten = false;
};
