#include <doctest/doctest.h>

#include <Rendering/BufferHandle.h>
#include <Rendering/RenderCommand.h>
#include <Rendering/RenderThread.h>
#include <Rendering/Renderer.h>
#include <Rendering/TexelReadback.h>
#include <Rendering/TextureReadback.h>
#include <Rendering/Driver/GFXDevice.h>

#include <Utils/Math/Vector4D.h>

#include <TestAsserts.h>
#include <TestDevice.h>
#include <TestWait.h>

#include <memory>
#include <thread>
#include <utility>
#include <vector>

// The hand-off between the main thread, which controls a RenderThread, and the render thread itself, on a real device.
// Each test pushes ReadBackBuffer commands as probes: the render thread fills one in, waiting for the GPU, while it runs
// the batch that holds it, so a probe that's ready shows its batch ran.

namespace
{
	bool IsReady(const Rendering::TextureReadback& readback)
	{
		return readback.IsReady.load(std::memory_order_acquire);
	}

	// Pushes a probe, which is ready once the render thread has run it
	std::shared_ptr<Rendering::TextureReadback> PushProbe(ScopedTestRenderThread& fixture)
	{
		const std::shared_ptr<Rendering::TextureReadback> probe = std::make_shared<Rendering::TextureReadback>();
		Rendering::RenderCommand_ReadBackBuffer* const command = fixture.GetArena().AllocType<Rendering::RenderCommand_ReadBackBuffer>();
		command->result = probe;
		fixture.Get().PushCommand(command);
		return probe;
	}
}

TEST_SUITE("Real device")
{
	TEST_CASE("SignalProcess hands over only what was pushed before it, and returns once the batch before has run")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderThread fixture;
		Rendering::RenderThread& thread = fixture.Get();

		const std::shared_ptr<Rendering::TextureReadback> first = PushProbe(fixture);
		CHECK_FALSE(IsReady(*first));
		thread.SignalProcess();
		const std::shared_ptr<Rendering::TextureReadback> second = PushProbe(fixture);
		REQUIRE(WaitUntil([&first]() { return IsReady(*first); }));
		// The render thread is idle now, and second waits for the next signal
		CHECK_FALSE(IsReady(*second));

		thread.SignalProcess();
		// Waits for second's batch, so nothing needs polling
		thread.SignalProcess();
		CHECK(IsReady(*second));
		CHECK(second->Width > 0);
		CHECK(second->Data.size() == static_cast<size_t>(second->Width) * second->Height * 4);
	}

	TEST_CASE("RunWhileIdle runs its task on the render thread, with the device, after the batch in flight, and returns once it has")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderThread fixture;
		Rendering::RenderThread& thread = fixture.Get();

		const std::shared_ptr<Rendering::TextureReadback> inFlight = PushProbe(fixture);
		thread.SignalProcess();

		std::thread::id ranOn;
		bool sawBatchRun = false;
		Rendering::TextureReadback readInTask;
		thread.RunWhileIdle([&]()
			{
				ranOn = std::this_thread::get_id();
				sawBatchRun = IsReady(*inFlight);
				// Only works where the device is attached (for OpenGL, its context is current there)
				thread.GetDevice().ReadBackBuffer(readInTask);
			});

		CHECK(ranOn != std::thread::id());
		CHECK(ranOn != std::this_thread::get_id());
		CHECK(sawBatchRun);
		CHECK(IsReady(readInTask));
		CHECK(readInTask.Width > 0);
		CHECK(readInTask.Data.size() == static_cast<size_t>(readInTask.Width) * readInTask.Height * 4);
	}

#ifdef RZE_ASSERTS_ENABLED
	TEST_CASE("Pushing a command off the main thread asserts")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderThread fixture;
		Rendering::RenderThread& thread = fixture.Get();

		// Made on the main thread, so only the push is off it
		const std::shared_ptr<Rendering::TextureReadback> probe = std::make_shared<Rendering::TextureReadback>();
		Rendering::RenderCommand_ReadBackBuffer* const command = fixture.GetArena().AllocType<Rendering::RenderCommand_ReadBackBuffer>();
		command->result = probe;
		const U32 assertCount = TestAsserts::CountAsserts([&thread, command]()
			{
				std::thread other([&thread, command]() { thread.PushCommand(command); });
				other.join();
			});
		CHECK(assertCount == 1);
		// The push went ahead, as an assert doesn't stop it, so the command runs with the last batch
		fixture.Shutdown();
		CHECK(IsReady(*probe));
	}
#endif

	TEST_CASE("Shutdown runs what was pushed since the last signal as one last batch, and destroys its commands")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderThread fixture;
		Rendering::RenderThread& thread = fixture.Get();

		const std::shared_ptr<Rendering::TextureReadback> handedOver = PushProbe(fixture);
		thread.SignalProcess();
		const std::shared_ptr<Rendering::TextureReadback> neverSignalled = PushProbe(fixture);

		fixture.Shutdown();
		CHECK(IsReady(*handedOver));
		CHECK(IsReady(*neverSignalled));
		// The commands held the other references
		CHECK(handedOver.use_count() == 1);
		CHECK(neverSignalled.use_count() == 1);
	}

#ifdef RZE_ASSERTS_ENABLED
	TEST_CASE("The Renderer asserts when it's used off the main thread")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderer renderer;

		const U32 assertCount = TestAsserts::CountAsserts([]()
			{
				std::thread other([]()
					{
						Rendering::Renderer::SetSyncInterval(0);
						Rendering::Renderer::Submit();
					});
				other.join();
			});
		// One each for making the command, pushing it, submitting and signalling
		CHECK(assertCount == 4);
	}
#endif

	TEST_CASE("What a mesh's buffers are made from is moved to the upload, not copied into the command arena")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderer renderer;
		constexpr size_t k_count = 1024 * 1024;

		std::vector<float> vertices(k_count, 1.0f);
		std::vector<U32> indices(k_count, 0);
		const Rendering::VertexBufferHandle vertexBuffer = Rendering::Renderer::CreateVertexBuffer(std::move(vertices), 3 * sizeof(float));
		const Rendering::IndexBufferHandle indexBuffer = Rendering::Renderer::CreateIndexBuffer(std::move(indices));
		CHECK(vertices.empty());
		CHECK(indices.empty());
		Rendering::Renderer::Submit();

		const Rendering::CommandArenaStats stats = Rendering::Renderer::GetCommandArenaStats();
		CHECK(stats.LastFrameBytes > 0);
		CHECK(stats.LastFrameBytes < 1024);
		CHECK(stats.PeakBytes >= stats.LastFrameBytes);

		// Returns once the render thread has made them
		Rendering::Renderer::Submit();
		CHECK(Rendering::Renderer::GetCommandArenaStats().LastFrameBytes == 0);
		CHECK(Rendering::Renderer::GetCommandArenaStats().PeakBytes == stats.PeakBytes);
	}

	TEST_CASE("The Renderer starts again after Shutdown, with a device that works")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		for (int run = 0; run < 2; ++run)
		{
			CAPTURE(run);
			ScopedTestRenderer renderer;
			const Rendering::RenderTargetHandle target = TestDevice::CreateColourTarget(1, 1);

			Rendering::Renderer::ClearRenderTarget(target, Vector4D(0.0f, 1.0f, 0.0f, 1.0f));
			const std::shared_ptr<Rendering::TexelReadback> readback = std::make_shared<Rendering::TexelReadback>();
			Rendering::Renderer::ReadTexel(target, 0, 0, readback);

			// Without its shutdown flags cleared, a restarted render thread ends at once, and this waits for ever
			Rendering::Renderer::Submit();
			REQUIRE(WaitUntil([&readback]() { return readback->IsReady.load(std::memory_order_acquire); }));
			CHECK(readback->Value == 0xFF00FF00);
		}
	}
}
