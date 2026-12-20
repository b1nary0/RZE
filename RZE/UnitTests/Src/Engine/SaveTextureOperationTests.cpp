#include <doctest/doctest.h>

#include <EngineCore/Async/AsyncOperationManager.h>
#include <EngineCore/Threading/JobSystem/JobScheduler.h>

#include <Graphics/SaveTextureOperation.h>

#include <Rendering/TexelReadback.h>
#include <Rendering/TextureReadback.h>

#include <Utils/Platform/Filepath.h>

#include <TestFolder.h>
#include <TestWait.h>

#include <STB/stb_image.h>

#include <filesystem>
#include <memory>
#include <vector>

// The render thread fills a readback in; here the test does, as no device runs in unit tests. The readback a device
// never fills in (e.g. one asked for as it shut down) is the "never ready" case.

namespace
{
	// An operation manager of the test's own, the engine's job scheduler running for its writes, and a folder to write in
	struct SaveTextureFixture
	{
		ScopedTestFolder Folder{ "UnitTestsTemp_SaveTexture" };
		AsyncOperationManager Manager;
		std::shared_ptr<Rendering::TextureReadback> Readback = std::make_shared<Rendering::TextureReadback>();

		SaveTextureFixture()
		{
			Threading::JobScheduler::Get().Initialize();
			Manager.Initialize();
		}

		~SaveTextureFixture()
		{
			Manager.ShutDown();
			Threading::JobScheduler::Get().ShutDown();
		}

		std::shared_ptr<SaveTextureOperation> StartSave(const Filepath& filepath)
		{
			std::shared_ptr<SaveTextureOperation> operation = std::make_shared<SaveTextureOperation>(Readback, filepath);
			Manager.Start(operation);
			return operation;
		}

		void TickFrames(int frameCount)
		{
			for (int frame = 0; frame < frameCount; ++frame)
			{
				Manager.Tick();
			}
		}

		// Ticks until operation has finished, or gives up (false)
		bool TickUntilFinished(const AsyncOperation& operation)
		{
			return WaitUntil([this, &operation]()
				{
					Manager.Tick();
					return operation.IsFinished();
				});
		}

		// As the render thread does once the copy has arrived
		void FillReadback(U32 width, U32 height, U32 bytesPerTexel, const std::vector<U8>& data)
		{
			Readback->Width = width;
			Readback->Height = height;
			Readback->BytesPerTexel = bytesPerTexel;
			Readback->Data = data;
			Readback->IsReady.store(true, std::memory_order_release);
		}
	};
}

TEST_CASE("Readbacks start not ready and empty")
{
	const Rendering::TextureReadback texture;
	CHECK_FALSE(texture.IsReady.load());
	CHECK(texture.Width == 0);
	CHECK(texture.Height == 0);
	CHECK(texture.Data.empty());

	const Rendering::TexelReadback texel;
	CHECK_FALSE(texel.IsReady.load());
	CHECK(texel.Value == 0);
}

TEST_CASE_FIXTURE(SaveTextureFixture, "A texture save waits for its readback, then writes it as an opaque PNG and succeeds")
{
	const Filepath filepath = Folder.GetFile("Image.png");
	const std::shared_ptr<SaveTextureOperation> operation = StartSave(filepath);
	CHECK(operation->GetStatusText() == "Reading the image back from the GPU");

	TickFrames(20);
	CHECK(operation->GetState() == EAsyncOperationState::Running);
	CHECK_FALSE(filepath.Exists());

	// Two texels; a render target's alpha isn't meant to be seen
	FillReadback(2, 1, 4, { 10, 20, 30, 0, 40, 50, 60, 128 });
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Succeeded);
	REQUIRE(filepath.Exists());

	int width = 0;
	int height = 0;
	int channels = 0;
	stbi_uc* const loaded = stbi_load(filepath.GetAbsolutePath().c_str(), &width, &height, &channels, STBI_rgb_alpha);
	REQUIRE(loaded != nullptr);
	CHECK(width == 2);
	CHECK(height == 1);
	CHECK(std::vector<U8>(loaded, loaded + 8) == std::vector<U8>{ 10, 20, 30, 255, 40, 50, 60, 255 });
	stbi_image_free(loaded);
}

TEST_CASE_FIXTURE(SaveTextureFixture, "A texture save fails, writing nothing, when the readback isn't RGBA8")
{
	const Filepath filepath = Folder.GetFile("Image.png");
	const std::shared_ptr<SaveTextureOperation> operation = StartSave(filepath);

	// One RGBA16F texel
	FillReadback(1, 1, 8, std::vector<U8>(8, 0));
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Failed);
	CHECK(operation->GetErrorText() == "Only RGBA8 textures can be saved as PNG");
	CHECK_FALSE(filepath.Exists());
}

TEST_CASE_FIXTURE(SaveTextureFixture, "A texture save fails when the file can't be written")
{
	// A folder, with something in it, where the file should go
	const Filepath filepath = Folder.GetFile("Image.png");
	Folder.AddFile("Image.png/Inside.txt");
	const std::shared_ptr<SaveTextureOperation> operation = StartSave(filepath);

	FillReadback(1, 1, 4, { 1, 2, 3, 4 });
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Failed);
	CHECK(operation->GetErrorText() == "Couldn't write " + filepath.GetRelativePath());
	CHECK(std::filesystem::is_directory(filepath.GetAbsolutePath()));
}

TEST_CASE_FIXTURE(SaveTextureFixture, "A texture save whose readback never comes keeps waiting, and can still be cancelled")
{
	const Filepath filepath = Folder.GetFile("Image.png");
	const std::shared_ptr<SaveTextureOperation> operation = StartSave(filepath);

	TickFrames(100);
	CHECK(operation->GetState() == EAsyncOperationState::Running);
	CHECK(operation->GetProgress() == 0.0f);

	operation->RequestCancel();
	REQUIRE(TickUntilFinished(*operation));
	CHECK(operation->GetState() == EAsyncOperationState::Cancelled);
	CHECK_FALSE(filepath.Exists());
}

TEST_CASE_FIXTURE(SaveTextureFixture, "A texture save still waiting when the manager shuts down is let go of without writing")
{
	const Filepath filepath = Folder.GetFile("Image.png");
	const std::shared_ptr<SaveTextureOperation> operation = StartSave(filepath);
	TickFrames(5);

	// As at the engine's exit; the fixture's own ShutDown then has nothing left to do
	Manager.ShutDown();
	CHECK(operation->IsCancellationRequested());
	CHECK_FALSE(operation->Succeeded());
	CHECK_FALSE(filepath.Exists());
}
