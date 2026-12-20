#include <Graphics/TextureFile.h>

#include <EngineCore/Async/AsyncOperationManager.h>

#include <Graphics/SaveTextureOperation.h>

#include <Rendering/Renderer.h>
#include <Rendering/TextureReadback.h>

#include <Utils/Platform/File.h>
#include <Utils/Platform/Filepath.h>

#include <STB/stb_image_write.h>

namespace
{
	constexpr U32 k_rgbaBytesPerTexel = 4;
}

namespace TextureFile
{
	bool WritePNG(const Filepath& filepath, U32 width, U32 height, const U8* rgba)
	{
		Filepath::CreateDir(filepath.GetAbsoluteDirectoryPath());

		// Beside it first, so anything loading the image (e.g. a file browser tile) never reads half of one
		const Filepath temporaryPath = File::GetTemporaryPathFor(filepath);
		const int stride = static_cast<int>(width * k_rgbaBytesPerTexel);
		const bool wasWritten = stbi_write_png(temporaryPath.GetAbsolutePath().c_str(), static_cast<int>(width), static_cast<int>(height),
			static_cast<int>(k_rgbaBytesPerTexel), rgba, stride) != 0;

		return File::MoveReplacing(temporaryPath, filepath) && wasWritten;
	}

	std::shared_ptr<AsyncOperation> SaveToPNG(const Rendering::TextureBuffer2DHandle& texture, const Filepath& filepath)
	{
		// Queued now rather than when the operation starts (next frame), so it reads what's been drawn so far and not
		// what a later frame draws over it
		std::shared_ptr<Rendering::TextureReadback> readback = std::make_shared<Rendering::TextureReadback>();
		Rendering::Renderer::ReadTexture(texture, readback);

		std::shared_ptr<AsyncOperation> operation = std::make_shared<SaveTextureOperation>(readback, filepath);
		RZE().GetAsyncOperationManager().Start(operation);
		return operation;
	}
}
