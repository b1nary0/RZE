#include <doctest/doctest.h>

#include <Rendering/Renderer.h>
#include <Rendering/TexelReadback.h>
#include <Rendering/TextureReadback.h>
#include <Rendering/Driver/GFXBuffer.h>
#include <Rendering/Driver/GFXDevice.h>
#include <Rendering/Driver/GFXDeviceFactory.h>

#include <Utils/Math/Vector4D.h>

#include <TestDevice.h>
#include <TestWait.h>

#include <memory>
#include <vector>

// Readbacks on a real device: what the GPU copies back, when each kind is ready, and what a device that shuts down
// first does with one still waiting. SaveTextureOperationTests covers what reads a readback, with the test filling it.

namespace
{
	const Vector4D k_red(1.0f, 0.0f, 0.0f, 1.0f);
	const Vector4D k_blue(0.0f, 0.0f, 1.0f, 1.0f);

	// One RGBA8 texel as a readback holds it, bytes R, G, B, A from the lowest
	const U64 k_redTexel = 0xFF0000FF;

	bool IsReady(const Rendering::TexelReadback& readback)
	{
		return readback.IsReady.load(std::memory_order_acquire);
	}

	bool IsReady(const Rendering::TextureReadback& readback)
	{
		return readback.IsReady.load(std::memory_order_acquire);
	}

	// Hands batches to the render thread until readback is ready, or gives up (false). A ReadTexture result is filled
	// in after a later batch, once the GPU has caught up.
	bool SubmitUntilReady(const Rendering::TextureReadback& readback)
	{
		return WaitUntil([&readback]()
			{
				Rendering::Renderer::Submit();
				return IsReady(readback);
			});
	}

	std::vector<U8> RepeatTexel(const std::vector<U8>& texel, size_t count)
	{
		std::vector<U8> texels;
		for (size_t i = 0; i < count; ++i)
		{
			texels.insert(texels.end(), texel.begin(), texel.end());
		}
		return texels;
	}
}

TEST_SUITE("Real device")
{
	TEST_CASE("A texel readback is ready once the render thread has run its batch, with the texel the GPU drew")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderer renderer;
		const Rendering::RenderTargetHandle target = TestDevice::CreateColourTarget(4, 2);

		Rendering::Renderer::ClearRenderTarget(target, k_red);
		const std::shared_ptr<Rendering::TexelReadback> readback = std::make_shared<Rendering::TexelReadback>();
		Rendering::Renderer::ReadTexel(target, 3, 1, readback);
		// Still waiting to be handed over
		CHECK_FALSE(IsReady(*readback));

		Rendering::Renderer::Submit();
		REQUIRE(WaitUntil([&readback]() { return IsReady(*readback); }));
		CHECK(readback->Value == k_redTexel);
	}

	TEST_CASE("A depth texel reads back in D3D's D24S8 layout: the depth in the low 24 bits, the stencil above")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderer renderer;

		// 1x1, as PickRenderStage's: D3D copies a depth texture only whole, so a texel of a bigger one can't be read
		Rendering::GFXTextureBufferParams params = {};
		params.Width = 1;
		params.Height = 1;
		params.SampleCount = 1;
		params.bIsDepthTexture = true;
		params.bIsShaderResource = true;
		const Rendering::TextureBuffer2DHandle depth = Rendering::Renderer::CreateTextureBuffer2D(params);

		// Depth 1, stencil 0
		Rendering::Renderer::ClearDepthStencilBuffer(depth);
		const std::shared_ptr<Rendering::TexelReadback> readback = std::make_shared<Rendering::TexelReadback>();
		Rendering::Renderer::ReadTexel(depth, 0, 0, readback);

		Rendering::Renderer::Submit();
		REQUIRE(WaitUntil([&readback]() { return IsReady(*readback); }));
		CHECK(readback->Value == 0x00FFFFFF);
	}

	TEST_CASE("A texture readback is ready a batch or more later, with the whole texture, rows top first and tightly packed")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderer renderer;
		// 3 wide, so a row is 12 bytes, which a D3D staging copy pads
		const Rendering::RenderTargetHandle target = TestDevice::CreateColourTarget(3, 2);
		const Rendering::RenderTargetHandle topRow = TestDevice::CreateColourTarget(3, 1);

		// Blue at y 0, red below it
		Rendering::Renderer::ClearRenderTarget(target, k_red);
		Rendering::Renderer::ClearRenderTarget(topRow, k_blue);
		Rendering::Renderer::CopyTextureRegion(topRow, 0, 0, 3, 1, target, 0, 0);
		const std::shared_ptr<Rendering::TextureReadback> readback = std::make_shared<Rendering::TextureReadback>();
		Rendering::Renderer::ReadTexture(target, readback);
		CHECK_FALSE(IsReady(*readback));

		REQUIRE(SubmitUntilReady(*readback));
		CHECK(readback->Width == 3);
		CHECK(readback->Height == 2);
		CHECK(readback->BytesPerTexel == 4);
		std::vector<U8> expected = RepeatTexel({ 0, 0, 255, 255 }, 3);
		const std::vector<U8> bottomRow = RepeatTexel({ 255, 0, 0, 255 }, 3);
		expected.insert(expected.end(), bottomRow.begin(), bottomRow.end());
		CHECK(readback->Data == expected);
	}

	TEST_CASE("A texture readback still waiting when the device shuts down is never filled in, and the device lets go of it")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		// The device alone, on this thread: through a RenderThread, Shutdown's last batch would finish the read first
		const TestWindow window;
		const std::unique_ptr<Rendering::IGFXDevice> device = Rendering::GFXDeviceFactory::CreateGFXDevice();
		device->SetWindow(window.GetHandle());
		device->Initialize(TestDevice::GetOptions());

		Rendering::GFXTextureBufferParams params = {};
		params.Width = 2;
		params.Height = 2;
		params.SampleCount = 1;
		params.MipLevels = 1;
		params.bIsShaderResource = true;
		std::shared_ptr<Rendering::ITextureBuffer2D> texture = device->CreateTextureBuffer2D();
		texture->Allocate(nullptr, params);

		const std::shared_ptr<Rendering::TextureReadback> readback = std::make_shared<Rendering::TextureReadback>();
		// Waits for a FinishReadbacks that never comes
		device->ReadTexture(*texture, readback);
		CHECK(readback.use_count() == 2);

		// A texture's GPU object goes through its device, so before the device does
		texture.reset();
		device->Shutdown();

		CHECK_FALSE(IsReady(*readback));
		CHECK(readback->Data.empty());
		CHECK(readback.use_count() == 1);
	}
}
