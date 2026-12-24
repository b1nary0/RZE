#include <doctest/doctest.h>

#include <RZE.h>

#include <EngineCore/Async/AsyncOperation.h>
#include <EngineCore/Async/AsyncOperationManager.h>
#include <EngineCore/Threading/JobSystem/JobScheduler.h>

#include <Graphics/TextureFile.h>

#include <Rendering/Renderer.h>

#include <Utils/Math/Vector4D.h>
#include <Utils/Platform/File.h>
#include <Utils/Platform/Filepath.h>

#include <TestDevice.h>
#include <TestFolder.h>
#include <TestWait.h>

#include <STB/stb_image.h>

#include <filesystem>
#include <memory>
#include <vector>

namespace
{
	// The engine's operation manager, which SaveToPNG starts its save in, and the job scheduler its write runs on
	struct EngineSaves
	{
		AsyncOperationManager& Manager = RZE().GetAsyncOperationManager();

		EngineSaves()
		{
			Threading::JobScheduler::Get().Initialize();
			Manager.Initialize();
		}

		~EngineSaves()
		{
			Manager.ShutDown();
			Threading::JobScheduler::Get().ShutDown();
		}
	};

	// The image at filepath, as RGBA8 texels; empty if it can't be read
	std::vector<U8> LoadTexels(const Filepath& filepath)
	{
		int width = 0;
		int height = 0;
		int channels = 0;
		stbi_uc* const loaded = stbi_load(filepath.GetAbsolutePath().c_str(), &width, &height, &channels, STBI_rgb_alpha);
		if (loaded == nullptr)
		{
			return {};
		}
		std::vector<U8> texels(loaded, loaded + static_cast<size_t>(width) * height * 4);
		stbi_image_free(loaded);
		return texels;
	}
}

TEST_CASE("WritePNG writes texels that read back the same, creating the folder")
{
	const ScopedTestFolder folder("UnitTestsTemp_TextureFile");
	const Filepath filepath = folder.GetFile("Nested/Folder/Image.png");

	constexpr U32 k_width = 3;
	constexpr U32 k_height = 2;
	std::vector<U8> texels;
	for (U32 i = 0; i < k_width * k_height; ++i)
	{
		texels.push_back(static_cast<U8>(i * 40));
		texels.push_back(static_cast<U8>(255 - i * 40));
		texels.push_back(static_cast<U8>(i * 7));
		texels.push_back(255);
	}

	REQUIRE(TextureFile::WritePNG(filepath, k_width, k_height, texels.data()));
	REQUIRE(filepath.Exists());
	CHECK_FALSE(File::GetTemporaryPathFor(filepath).Exists());

	int width = 0;
	int height = 0;
	int channels = 0;
	stbi_uc* const loaded = stbi_load(filepath.GetAbsolutePath().c_str(), &width, &height, &channels, STBI_rgb_alpha);
	REQUIRE(loaded != nullptr);

	CHECK(width == static_cast<int>(k_width));
	CHECK(height == static_cast<int>(k_height));
	CHECK(std::vector<U8>(loaded, loaded + texels.size()) == texels);

	stbi_image_free(loaded);
}

TEST_CASE("WritePNG replaces an existing file whole")
{
	const ScopedTestFolder folder("UnitTestsTemp_TextureFile");
	const Filepath filepath = folder.AddFile("Image.png");

	const U8 texel[4] = { 10, 20, 30, 255 };
	REQUIRE(TextureFile::WritePNG(filepath, 1, 1, texel));
	CHECK_FALSE(File::GetTemporaryPathFor(filepath).Exists());

	int width = 0;
	int height = 0;
	int channels = 0;
	stbi_uc* const loaded = stbi_load(filepath.GetAbsolutePath().c_str(), &width, &height, &channels, STBI_rgb_alpha);
	REQUIRE(loaded != nullptr);
	CHECK(width == 1);
	CHECK(loaded[2] == 30);
	stbi_image_free(loaded);
}

TEST_SUITE("Real device")
{
	// ViewCapture::Capture draws into its target and saves it the same way, so two captures in one frame rely on this
	TEST_CASE("SaveToPNG reads the texture as drawn so far, so two saves of one target in a frame each keep their own image")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		const ScopedTestFolder folder("UnitTestsTemp_TextureFileDevice");
		ScopedTestRenderer renderer;
		EngineSaves saves;
		const Rendering::RenderTargetHandle target = TestDevice::CreateColourTarget(2, 2);
		const Filepath redPath = folder.GetFile("Red.png");
		const Filepath bluePath = folder.GetFile("Blue.png");

		// One batch: a read queued any later would see blue in both
		Rendering::Renderer::ClearRenderTarget(target, Vector4D(1.0f, 0.0f, 0.0f, 1.0f));
		const std::shared_ptr<AsyncOperation> redSave = TextureFile::SaveToPNG(target, redPath);
		Rendering::Renderer::ClearRenderTarget(target, Vector4D(0.0f, 0.0f, 1.0f, 1.0f));
		const std::shared_ptr<AsyncOperation> blueSave = TextureFile::SaveToPNG(target, bluePath);

		REQUIRE(WaitUntil([&]()
			{
				Rendering::Renderer::Submit();
				saves.Manager.Tick();
				return redSave->IsFinished() && blueSave->IsFinished();
			}));
		REQUIRE(redSave->Succeeded());
		REQUIRE(blueSave->Succeeded());

		std::vector<U8> red;
		std::vector<U8> blue;
		for (int texel = 0; texel < 4; ++texel)
		{
			red.insert(red.end(), { 255, 0, 0, 255 });
			blue.insert(blue.end(), { 0, 0, 255, 255 });
		}
		CHECK(LoadTexels(redPath) == red);
		CHECK(LoadTexels(bluePath) == blue);
	}
}
