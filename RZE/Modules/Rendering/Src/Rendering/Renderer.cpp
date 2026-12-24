#include <Rendering/Renderer.h>

#include <Utils/HashUtils.h>
#include <Utils/Threading.h>
#include <Utils/DebugUtils/Debug.h>
#include <Utils/Math/Vector2D.h>
#include <Utils/Math/Vector4D.h>
#include <Utils/Memory/MemoryUtils.h>
#include <Utils/Platform/Filepath.h>

#include <Rendering/RenderCommand.h>
#include <Rendering/StateTracker.h>
#include <Rendering/UIFrameData.h>

#include <Rendering/Driver/GFXDevice.h>
#include <Rendering/Driver/GFXDeviceFactory.h>
#include <Rendering/ImGui/ImGuiRenderer.h>

#include <imgui/imgui.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace Rendering
{
	// The size of each command arena. Commands and per-frame data (constants, instances) go in it. Mesh and texture data
	// doesn't. In 2026-12, frames used under 2 MB in the project's scenes and 54 MB with 100,000 objects
	// (Tools/StressScene). It isn't larger because Windows commits all of it up front.
	static const size_t k_commandArenaSize = MemoryUtils::Megabytes(64);

	RenderThread Renderer::m_renderThread;
	MemArena Renderer::m_producerArena;
	MemArena Renderer::m_consumerArena;
	std::shared_ptr<UIFrameData> Renderer::m_uiFrameData;
	int Renderer::m_uiFrameNumber = -1;
	std::vector<TextureBuffer2DHandle> Renderer::m_uiTextures;
#ifdef RZE_RENDER_STATS
	DrawCounts Renderer::m_drawCounts;
	StateTracker Renderer::m_stateTracker;
#endif
	std::vector<std::shared_ptr<TextureReadback>> Renderer::m_backBufferReadbacks;

#ifdef RZE_RENDER_STATS
	// A target bind's Detail for the back buffer, which has no object of its own. A depth slice is never this high.
	constexpr U64 k_backBufferTarget = ~0ull;

	// Counts a bind of one of the slots StateTracker tracks (Renderer::CountStateBind)
#define RZE_COUNT_STATE_BIND(...) CountStateBind(__VA_ARGS__)
	// Counts a draw call of instances instances
#define RZE_COUNT_DRAW(instances) do { ++m_drawCounts.DrawCalls; m_drawCounts.Instances += (instances); } while (0)
#else
// Without render stats the counting is gone, its arguments with it: none of them is worked out
#define RZE_COUNT_STATE_BIND(...) do {} while (0)
#define RZE_COUNT_DRAW(instances) do {} while (0)
#endif

	template <typename TCommand>
	TCommand* Renderer::AllocateCommand()
	{
		AssertMsg(Threading::IsMainThread(), "Render commands are made on the main thread only");
		return m_producerArena.AllocType<TCommand>();
	}

	void* Renderer::CopyToCommandData(const void* data, size_t size, size_t paddedSize)
	{
		AssertMsg(Threading::IsMainThread(), "Render command data is made on the main thread only");
		AssertExpr(size <= paddedSize);
		if (data == nullptr)
		{
			return nullptr;
		}

		// Alloc zeroes the memory, so the padding is already zero
		void* const copy = m_producerArena.Alloc(paddedSize);
		memcpy(copy, data, size);
		return copy;
	}

	void Renderer::SubmitCommands()
	{
		AssertMsg(Threading::IsMainThread(), "Render commands are submitted on the main thread only");
		// Waits for the previous batch to finish. That batch was in the consumer arena, which can then be reset.
		m_renderThread.SignalProcess();

		std::swap(m_producerArena, m_consumerArena);
		m_producerArena.Reset();
	}

	void Renderer::Initialize(void* windowHandle, const GFXDeviceOptions& deviceOptions)
	{
		m_producerArena = MemArena("Render command arena", k_commandArenaSize);
		m_consumerArena = MemArena("Render command arena", k_commandArenaSize);

		m_renderThread.Initialize(windowHandle, deviceOptions);
	}

	void Renderer::Shutdown()
	{
		// Before the device goes. A UI command still waiting to run holds the frame data, and its textures, itself.
		m_uiFrameData.reset();
		m_uiTextures.clear();
		m_renderThread.Shutdown();

		// The render thread has run its last batch, so nothing uses these any more
		m_producerArena = MemArena();
		m_consumerArena = MemArena();
	}

	void Renderer::BeginFrame(const char* frameName)
	{
		RenderCommand_BeginFrame* command = AllocateCommand<RenderCommand_BeginFrame>();
		command->frameName = frameName;

		m_renderThread.PushCommand(command);
	}

	void Renderer::EndFrame()
	{
		RenderCommand_EndFrame* command = AllocateCommand<RenderCommand_EndFrame>();
		m_renderThread.PushCommand(command);
	}

	void Renderer::Begin(const char* drawSetName)
	{
		RenderCommand_Begin* command = AllocateCommand<RenderCommand_Begin>();
		command->drawSetName = drawSetName;

		m_renderThread.PushCommand(command);
#ifdef RZE_RENDER_STATS
		// A pass starts from nothing known: the rasterizer state is reset, and the passes before it don't count
		m_stateTracker.Clear();
#endif
	}

	void Renderer::End()
	{
		RenderCommand_End* command = AllocateCommand<RenderCommand_End>();

		m_renderThread.PushCommand(command);
	}

#ifdef RZE_RENDER_STATS
	void Renderer::BeginGPUScope(U32 id)
	{
		RenderCommand_BeginGPUScope* command = AllocateCommand<RenderCommand_BeginGPUScope>();
		command->id = id;

		m_renderThread.PushCommand(command);
	}

	void Renderer::EndGPUScope()
	{
		RenderCommand_EndGPUScope* command = AllocateCommand<RenderCommand_EndGPUScope>();

		m_renderThread.PushCommand(command);
	}
#endif

	void Renderer::DevicePresent()
	{
		// After everything this frame draws, and before Present, which may discard the back buffer (flip model)
		for (const std::shared_ptr<TextureReadback>& readback : m_backBufferReadbacks)
		{
			RenderCommand_ReadBackBuffer* readCommand = AllocateCommand<RenderCommand_ReadBackBuffer>();
			readCommand->result = readback;
			m_renderThread.PushCommand(readCommand);
		}
		m_backBufferReadbacks.clear();

		RenderCommand_DevicePresent* command = AllocateCommand<RenderCommand_DevicePresent>();
		m_renderThread.PushCommand(command);

		SubmitCommands();
	}

	void Renderer::Submit()
	{
		SubmitCommands();
	}

	CommandArenaStats Renderer::GetCommandArenaStats()
	{
		CommandArenaStats stats;
		stats.SizeBytes = m_consumerArena.GetSize();
		stats.LastFrameBytes = m_consumerArena.GetUsedBytes();
		stats.PeakBytes = std::max(m_producerArena.GetPeakBytes(), m_consumerArena.GetPeakBytes());
		return stats;
	}

	void Renderer::SetSyncInterval(U32 interval)
	{
		RenderCommand_SetSyncInterval* command = AllocateCommand<RenderCommand_SetSyncInterval>();
		command->interval = interval;

		m_renderThread.PushCommand(command);
	}

#ifdef RZE_RENDER_STATS
	void Renderer::SetGPUStatistics(bool count)
	{
		RenderCommand_SetGPUStatistics* command = AllocateCommand<RenderCommand_SetGPUStatistics>();
		command->count = count;

		m_renderThread.PushCommand(command);
	}
#endif

	bool Renderer::WaitForPresentSlot(U32 timeoutMS)
	{
		return m_renderThread.WaitForPresentSlot(timeoutMS);
	}

#ifdef RZE_RENDER_STATS
	RenderThreadStats Renderer::GetRenderThreadStats()
	{
		return m_renderThread.GetStats();
	}

	DrawCounts Renderer::TakeDrawCounts()
	{
		const DrawCounts counts = m_drawCounts;
		m_drawCounts = DrawCounts();
		return counts;
	}
#endif

	void Renderer::HandleWindowResize(const Vector2D& newSize)
	{
		RenderCommand_HandleWindowResize* command = AllocateCommand<RenderCommand_HandleWindowResize>();
		command->size = newSize;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ImGuiRender()
	{
		ImDrawData* drawData = ImGui::GetDrawData();
		// Before the first UI frame there's nothing to draw
		if (drawData == nullptr)
		{
			return;
		}

		// A frame without a UI update has the same draw data as the last UI frame, so it draws that frame's copy again.
		// The render thread may still be drawing the old copy when a new one replaces it, so whichever side lets go of a
		// copy last deletes it, and lets go of the textures it draws.
		if (ImGui::GetFrameCount() != m_uiFrameNumber)
		{
			// ImGui (1.92+) asks the backend to create/update/destroy textures (e.g. the font atlas when new glyphs
			// are rasterized). The render thread runs a frame behind on a cloned ImDrawData, so service those
			// requests here while the render thread is idle rather than racing it on the ImTextureData.
			if (drawData->Textures != nullptr)
			{
				bool hasPendingTextures = false;
				for (ImTextureData* tex : *drawData->Textures)
				{
					hasPendingTextures |= (tex->Status != ImTextureStatus_OK);
				}

				if (hasPendingTextures)
				{
					IImGuiRenderer& imguiRenderer = m_renderThread.GetImGuiRenderer();
					m_renderThread.RunWhileIdle([drawData, &imguiRenderer]()
					{
						for (ImTextureData* tex : *drawData->Textures)
						{
							if (tex->Status != ImTextureStatus_OK)
							{
								imguiRenderer.UpdateTexture(tex);
							}
						}
					});
				}
			}

			m_uiFrameData = std::make_shared<UIFrameData>(*drawData, std::move(m_uiTextures));
			m_uiTextures.clear();
			m_uiFrameNumber = ImGui::GetFrameCount();
		}

		RenderCommand_ImGuiRender* command = AllocateCommand<RenderCommand_ImGuiRender>();
		command->uiFrameData = m_uiFrameData;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ImGuiNewFrame()
	{
		m_renderThread.GetImGuiRenderer().NewFrame();
	}

	EGraphicsAPI Renderer::GetGraphicsAPI()
	{
		return GFXDeviceFactory::GetGraphicsAPI();
	}

	void Renderer::KeepTextureForUI(const TextureBuffer2DHandle& texture)
	{
		m_uiTextures.push_back(texture);
	}

	VertexBufferHandle Renderer::CreateVertexBuffer(std::vector<float>&& vertices, U32 stride)
	{
		RenderCommand_CreateVertexBuffer* command = AllocateCommand<RenderCommand_CreateVertexBuffer>();

		command->bufferPtr = m_renderThread.GetDevice().CreateVertexBuffer();
		command->capacityBytes = vertices.size() * sizeof(float);
		command->stride = stride;
		command->vertices = std::move(vertices);

		m_renderThread.PushCommand(command);

		return VertexBufferHandle(command->bufferPtr);
	}

	VertexBufferHandle Renderer::CreateDynamicVertexBuffer(size_t capacityBytes, U32 stride)
	{
		RenderCommand_CreateVertexBuffer* command = AllocateCommand<RenderCommand_CreateVertexBuffer>();

		command->bufferPtr = m_renderThread.GetDevice().CreateVertexBuffer();
		command->capacityBytes = capacityBytes;
		command->stride = stride;
		command->isDynamic = true;

		m_renderThread.PushCommand(command);

		return VertexBufferHandle(command->bufferPtr);
	}

	void Renderer::UpdateVertexBuffer(const VertexBufferHandle& buffer, const void* data, size_t size)
	{
		RenderCommand_UpdateVertexBuffer* command = AllocateCommand<RenderCommand_UpdateVertexBuffer>();
		command->bufferHandle = buffer;
		command->size = size;
		command->data = CopyToCommandData(data, size, size);

		m_renderThread.PushCommand(command);
	}

	IndexBufferHandle Renderer::CreateIndexBuffer(std::vector<U32>&& indices)
	{
		RenderCommand_CreateIndexBuffer* command = AllocateCommand<RenderCommand_CreateIndexBuffer>();
		command->bufferPtr = m_renderThread.GetDevice().CreateIndexBuffer();
		command->indices = std::move(indices);

		m_renderThread.PushCommand(command);

		return IndexBufferHandle(command->bufferPtr);
	}

	ConstantBufferHandle Renderer::CreateConstantBuffer(void* data, size_t dataTypeSize, U32 alignment, size_t count)
	{
		RenderCommand_CreateConstantBuffer* command = AllocateCommand<RenderCommand_CreateConstantBuffer>();
		command->bufferPtr = m_renderThread.GetDevice().CreateConstantBuffer(alignment);
		command->count = count;
		command->data = CopyToCommandData(data, dataTypeSize * count, dataTypeSize * count);
		command->dataTypeSize = dataTypeSize;

		m_renderThread.PushCommand(command);

		return ConstantBufferHandle(command->bufferPtr);
	}

	TextureBuffer2DHandle Renderer::CreateTextureBuffer2D(const GFXTextureBufferParams& params)
	{
		return CreateTextureBuffer2D(TexelBuffer(), params);
	}

	TextureBuffer2DHandle Renderer::CreateTextureBuffer2D(TexelBuffer&& texels, const GFXTextureBufferParams& params)
	{
		RenderCommand_CreateTextureBuffer2D* command = AllocateCommand<RenderCommand_CreateTextureBuffer2D>();
		command->bufferPtr = m_renderThread.GetDevice().CreateTextureBuffer2D();
		command->texels = std::move(texels);
		command->params = params;

		m_renderThread.PushCommand(command);

		return TextureBuffer2DHandle(command->bufferPtr);
	}

	VertexShaderHandle Renderer::CreateVertexShader(const Filepath& filePath, const ShaderInputLayout& inputLayout)
	{
		RenderCommand_CreateVertexShader* command = AllocateCommand<RenderCommand_CreateVertexShader>();
		command->bufferPtr = m_renderThread.GetDevice().CreateVertexShader();
		command->shaderInputLayout = inputLayout;
		command->filepath = filePath;

		m_renderThread.PushCommand(command);

		return VertexShaderHandle(command->bufferPtr);
	}

	PixelShaderHandle Renderer::CreatePixelShader(const Filepath& filePath)
	{
		RenderCommand_CreatePixelShader* command = AllocateCommand<RenderCommand_CreatePixelShader>();
		command->bufferPtr = m_renderThread.GetDevice().CreatePixelShader();
		command->filepath = filePath;

		m_renderThread.PushCommand(command);

		return PixelShaderHandle(command->bufferPtr);
	}

	ComputeShaderHandle Renderer::CreateComputeShader(const Filepath& filePath)
	{
		RenderCommand_CreateComputeShader* command = AllocateCommand<RenderCommand_CreateComputeShader>();
		command->bufferPtr = m_renderThread.GetDevice().CreateComputeShader();
		command->filepath = filePath;

		m_renderThread.PushCommand(command);

		return ComputeShaderHandle(command->bufferPtr);
	}

#ifdef RZE_RENDER_STATS
	void Renderer::CountStateBind(EStateKind kind, U32 slot, const void* object, const void* related, U64 detail)
	{
		StateBinding binding;
		binding.Object = object;
		binding.Related = related;
		binding.Detail = detail;

		GPUStateChangeCount& change = m_drawCounts.StateChanges.ByCategory[static_cast<U32>(GetStateCategory(kind))];
		++change.Binds;
		if (m_stateTracker.Bind(kind, slot, binding))
		{
			++change.Repeats;
		}
	}
#endif

	void Renderer::InternalUploadDataToBuffer(const ConstantBufferHandle& buffer, const void* data, size_t dataSize)
	{
		RenderCommand_UploadDataToBuffer* command = AllocateCommand<RenderCommand_UploadDataToBuffer>();
		command->bufferHandle = buffer;

		// UpdateData reads the buffer's whole size, padding included
		command->data = CopyToCommandData(data, dataSize, MemoryUtils::AlignSize(dataSize, buffer.m_buffer->GetAlignment()));

		m_renderThread.PushCommand(command);
	}

	void Renderer::ReleaseVertexShader(VertexShaderHandle& shaderHandle)
	{
		RenderCommand_ReleaseVertexShader* command = AllocateCommand<RenderCommand_ReleaseVertexShader>();
		command->shaderHandle = shaderHandle;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ReleasePixelShader(PixelShaderHandle& shaderHandle)
	{
		RenderCommand_ReleasePixelShader* command = AllocateCommand<RenderCommand_ReleasePixelShader>();
		command->shaderHandle = shaderHandle;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ReleaseComputeShader(ComputeShaderHandle& shaderHandle)
	{
		RenderCommand_ReleaseComputeShader* command = AllocateCommand<RenderCommand_ReleaseComputeShader>();
		command->shaderHandle = shaderHandle;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ClearDepthStencilBuffer(const TextureBuffer2DHandle& buffer)
	{
		RenderCommand_ClearDepthStencilBuffer* command = AllocateCommand<RenderCommand_ClearDepthStencilBuffer>();
		command->bufferHandle = buffer;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ClearDepthStencilSlice(const TextureBuffer2DHandle& buffer, U32 slice)
	{
		RenderCommand_ClearDepthStencilBuffer* command = AllocateCommand<RenderCommand_ClearDepthStencilBuffer>();
		command->bufferHandle = buffer;
		command->bEverySlice = false;
		command->slice = slice;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ClearRenderTargets()
	{
		RenderCommand_ClearRenderTargets* command = AllocateCommand<RenderCommand_ClearRenderTargets>();

		RZE_COUNT_STATE_BIND(EStateKind::Targets, 0, nullptr);
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetRenderTargetBackBuffer()
	{
		RenderCommand_SetRenderTargetBackBuffer* command = AllocateCommand<RenderCommand_SetRenderTargetBackBuffer>();

		RZE_COUNT_STATE_BIND(EStateKind::Targets, 0, nullptr, nullptr, k_backBufferTarget);
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetDepthTarget(const TextureBuffer2DHandle& depthTexture, U32 slice)
	{
		RenderCommand_SetDepthTarget* command = AllocateCommand<RenderCommand_SetDepthTarget>();
		command->depthTexture = depthTexture;
		command->slice = slice;

		RZE_COUNT_STATE_BIND(EStateKind::Targets, 0, nullptr, depthTexture.m_buffer.get(), slice);
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetColourTarget(const RenderTargetHandle& colourTarget)
	{
		RenderCommand_SetColourTarget* command = AllocateCommand<RenderCommand_SetColourTarget>();
		command->colourTarget = colourTarget;
		command->hasDepth = false;

		RZE_COUNT_STATE_BIND(EStateKind::Targets, 0, colourTarget.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetColourTarget(const RenderTargetHandle& colourTarget, const TextureBuffer2DHandle& depthTexture)
	{
		RenderCommand_SetColourTarget* command = AllocateCommand<RenderCommand_SetColourTarget>();
		command->colourTarget = colourTarget;
		command->depthTexture = depthTexture;
		command->hasDepth = true;

		RZE_COUNT_STATE_BIND(EStateKind::Targets, 0, colourTarget.m_buffer.get(), depthTexture.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::GenerateMips(const TextureBuffer2DHandle& texture)
	{
		RenderCommand_GenerateMips* command = AllocateCommand<RenderCommand_GenerateMips>();
		command->texture = texture;

		m_renderThread.PushCommand(command);
	}

	void Renderer::GenerateMips(const TextureBuffer2DHandle& texture, U32 firstSlice, U32 sliceCount)
	{
		AssertExpr(sliceCount > 0);
		RenderCommand_GenerateMips* command = AllocateCommand<RenderCommand_GenerateMips>();
		command->texture = texture;
		command->firstSlice = firstSlice;
		command->sliceCount = sliceCount;

		m_renderThread.PushCommand(command);
	}

	void Renderer::CopyTexture(const TextureBuffer2DHandle& source, const TextureBuffer2DHandle& destination)
	{
		RenderCommand_CopyTexture* command = AllocateCommand<RenderCommand_CopyTexture>();
		command->source = source;
		command->destination = destination;

		m_renderThread.PushCommand(command);
	}

	void Renderer::CopyTextureRegion(const TextureBuffer2DHandle& source, U32 sourceX, U32 sourceY, U32 width, U32 height,
		const TextureBuffer2DHandle& destination, U32 destinationX, U32 destinationY)
	{
		RenderCommand_CopyTextureRegion* command = AllocateCommand<RenderCommand_CopyTextureRegion>();
		command->source = source;
		command->sourceX = sourceX;
		command->sourceY = sourceY;
		command->width = width;
		command->height = height;
		command->destination = destination;
		command->destinationX = destinationX;
		command->destinationY = destinationY;

		m_renderThread.PushCommand(command);
	}

	void Renderer::CopyTextureSlice(const TextureBuffer2DHandle& source, U32 sourceSlice, const TextureBuffer2DHandle& destination, U32 destinationSlice)
	{
		RenderCommand_CopyTextureSlice* command = AllocateCommand<RenderCommand_CopyTextureSlice>();
		command->source = source;
		command->sourceSlice = sourceSlice;
		command->destination = destination;
		command->destinationSlice = destinationSlice;

		m_renderThread.PushCommand(command);
	}

	void Renderer::ReadTexel(const TextureBuffer2DHandle& texture, U32 x, U32 y, std::shared_ptr<TexelReadback> result)
	{
		RenderCommand_ReadTexel* command = AllocateCommand<RenderCommand_ReadTexel>();
		command->texture = texture;
		command->x = x;
		command->y = y;
		command->result = std::move(result);

		m_renderThread.PushCommand(command);
	}

	void Renderer::ReadTexture(const TextureBuffer2DHandle& texture, std::shared_ptr<TextureReadback> result)
	{
		RenderCommand_ReadTexture* command = AllocateCommand<RenderCommand_ReadTexture>();
		command->texture = texture;
		command->result = std::move(result);

		m_renderThread.PushCommand(command);
	}

	void Renderer::ReadBackBuffer(const std::shared_ptr<TextureReadback>& result)
	{
		m_backBufferReadbacks.push_back(result);
	}

	void Renderer::ClearRenderTarget(const RenderTargetHandle& renderTarget, const Vector4D& colour)
	{
		RenderCommand_ClearRenderTarget* command = AllocateCommand<RenderCommand_ClearRenderTarget>();
		command->renderTarget = renderTarget;
		command->colour = colour;

		m_renderThread.PushCommand(command);
	}

	void Renderer::SetViewport(const ViewportParams& viewportParams)
	{
		RenderCommand_SetViewport* command = AllocateCommand<RenderCommand_SetViewport>();
		command->params = viewportParams;

		RZE_COUNT_STATE_BIND(EStateKind::Viewport, 0, nullptr, nullptr, HashUtils::HashFloats(
			{ viewportParams.Width, viewportParams.Height, viewportParams.MinDepth, viewportParams.MaxDepth, viewportParams.TopLeftX, viewportParams.TopLeftY }));
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetInputLayout(const VertexShaderHandle& vertexShader)
	{
		RenderCommand_SetInputLayout* command = AllocateCommand<RenderCommand_SetInputLayout>();
		command->shaderHandle = vertexShader;

		RZE_COUNT_STATE_BIND(EStateKind::InputLayout, 0, vertexShader.m_shader.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetPrimitiveTopology(EPrimitiveTopology topologyType)
	{
		RenderCommand_SetPrimitiveTopology* command = AllocateCommand<RenderCommand_SetPrimitiveTopology>();
		command->topology = topologyType;

		RZE_COUNT_STATE_BIND(EStateKind::Topology, 0, nullptr, nullptr, static_cast<U64>(topologyType));
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetRasterizerState(ERasterizerState state)
	{
		RenderCommand_SetRasterizerState* command = AllocateCommand<RenderCommand_SetRasterizerState>();
		command->state = state;

		RZE_COUNT_STATE_BIND(EStateKind::Rasterizer, 0, nullptr, nullptr, static_cast<U64>(state));
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetBlendState(EBlendState state)
	{
		RenderCommand_SetBlendState* command = AllocateCommand<RenderCommand_SetBlendState>();
		command->state = state;

		RZE_COUNT_STATE_BIND(EStateKind::Blend, 0, nullptr, nullptr, static_cast<U64>(state));
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetDepthState(EDepthState state)
	{
		RenderCommand_SetDepthState* command = AllocateCommand<RenderCommand_SetDepthState>();
		command->state = state;

		RZE_COUNT_STATE_BIND(EStateKind::Depth, 0, nullptr, nullptr, static_cast<U64>(state));
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetVertexShader(const VertexShaderHandle& vertexShader)
	{
		RenderCommand_SetVertexShader* command = AllocateCommand<RenderCommand_SetVertexShader>();
		command->shaderHandle = vertexShader;

		RZE_COUNT_STATE_BIND(EStateKind::VertexShader, 0, vertexShader.m_shader.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetPixelShader(const PixelShaderHandle& pixelShader)
	{
		RenderCommand_SetPixelShader* command = AllocateCommand<RenderCommand_SetPixelShader>();
		command->shaderHandle = pixelShader;

		RZE_COUNT_STATE_BIND(EStateKind::PixelShader, 0, pixelShader.m_shader.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::UnsetPixelShader()
	{
		RenderCommand_UnsetPixelShader* command = AllocateCommand<RenderCommand_UnsetPixelShader>();

		RZE_COUNT_STATE_BIND(EStateKind::PixelShader, 0, nullptr);
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetConstantBufferVS(const ConstantBufferHandle& buffer, U32 bufferSlot)
	{
		RenderCommand_SetConstantBufferVS* command = AllocateCommand<RenderCommand_SetConstantBufferVS>();
		command->bufferHandle = buffer;
		command->bufferSlot = bufferSlot;

		RZE_COUNT_STATE_BIND(EStateKind::ConstantBufferVS, bufferSlot, buffer.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetConstantBufferPS(const ConstantBufferHandle& buffer, U32 bufferSlot)
	{
		RenderCommand_SetConstantBufferPS* command = AllocateCommand<RenderCommand_SetConstantBufferPS>();
		command->bufferHandle = buffer;
		command->bufferSlot = bufferSlot;

		RZE_COUNT_STATE_BIND(EStateKind::ConstantBufferPS, bufferSlot, buffer.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetVertexBuffer(const VertexBufferHandle& buffer, U32 bufferSlot)
	{
		RenderCommand_SetVertexBuffer* command = AllocateCommand<RenderCommand_SetVertexBuffer>();
		command->bufferHandle = buffer;
		command->bufferSlot = bufferSlot;

		RZE_COUNT_STATE_BIND(EStateKind::VertexBuffer, bufferSlot, buffer.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetIndexBuffer(const IndexBufferHandle& buffer)
	{
		RenderCommand_SetIndexBuffer* command = AllocateCommand<RenderCommand_SetIndexBuffer>();
		command->bufferHandle = buffer;

		RZE_COUNT_STATE_BIND(EStateKind::IndexBuffer, 0, buffer.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetTextureResource(const TextureBuffer2DHandle& texture, U32 textureSlot)
	{
		RenderCommand_SetTextureResource* command = AllocateCommand<RenderCommand_SetTextureResource>();
		command->bufferHandle = texture;
		command->bufferSlot = textureSlot;

		RZE_COUNT_STATE_BIND(EStateKind::TexturePS, textureSlot, texture.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::UnsetTextureResource(U32 textureSlot)
	{
		RenderCommand_UnsetTextureResource* command = AllocateCommand<RenderCommand_UnsetTextureResource>();
		command->textureSlot = textureSlot;

		RZE_COUNT_STATE_BIND(EStateKind::TexturePS, textureSlot, nullptr);
		m_renderThread.PushCommand(command);
	}

	void Renderer::Draw(const VertexBufferHandle& vertexBuffer, size_t count)
	{
		RenderCommand_Draw* command = AllocateCommand<RenderCommand_Draw>();
		command->vertexBuffer = vertexBuffer;
		command->count = count;

		m_renderThread.PushCommand(command);
		RZE_COUNT_DRAW(1);
	}

	void Renderer::DrawIndexed(const IndexBufferHandle& indexBuffer)
	{
		RenderCommand_DrawIndexed* command = AllocateCommand<RenderCommand_DrawIndexed>();
		command->indexBuffer = indexBuffer;

		m_renderThread.PushCommand(command);
		RZE_COUNT_DRAW(1);
	}

	void Renderer::DrawIndexedInstanced(const IndexBufferHandle& indexBuffer, U32 instanceCount, U32 startInstance)
	{
		RenderCommand_DrawIndexedInstanced* command = AllocateCommand<RenderCommand_DrawIndexedInstanced>();
		command->indexBuffer = indexBuffer;
		command->instanceCount = instanceCount;
		command->startInstance = startInstance;

		m_renderThread.PushCommand(command);
		RZE_COUNT_DRAW(instanceCount);
	}

	void Renderer::DrawFullScreenQuad()
	{
		RenderCommand_DrawFullScreenQuad* command = AllocateCommand<RenderCommand_DrawFullScreenQuad>();

		m_renderThread.PushCommand(command);
		RZE_COUNT_DRAW(1);
	}

	void Renderer::SetComputeShader(const ComputeShaderHandle& computeShader)
	{
		RenderCommand_SetComputeShader* command = AllocateCommand<RenderCommand_SetComputeShader>();
		command->shaderHandle = computeShader;

		RZE_COUNT_STATE_BIND(EStateKind::ComputeShader, 0, computeShader.m_shader.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetConstantBufferCS(const ConstantBufferHandle& buffer, U32 bufferSlot)
	{
		RenderCommand_SetConstantBufferCS* command = AllocateCommand<RenderCommand_SetConstantBufferCS>();
		command->bufferHandle = buffer;
		command->bufferSlot = bufferSlot;

		RZE_COUNT_STATE_BIND(EStateKind::ConstantBufferCS, bufferSlot, buffer.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetTextureResourceCS(const TextureBuffer2DHandle& texture, U32 textureSlot)
	{
		RenderCommand_SetTextureResourceCS* command = AllocateCommand<RenderCommand_SetTextureResourceCS>();
		command->bufferHandle = texture;
		command->bufferSlot = textureSlot;

		RZE_COUNT_STATE_BIND(EStateKind::TextureCS, textureSlot, texture.m_buffer.get());
		m_renderThread.PushCommand(command);
	}

	void Renderer::UnsetTextureResourceCS(U32 textureSlot)
	{
		RenderCommand_UnsetTextureResourceCS* command = AllocateCommand<RenderCommand_UnsetTextureResourceCS>();
		command->textureSlot = textureSlot;

		RZE_COUNT_STATE_BIND(EStateKind::TextureCS, textureSlot, nullptr);
		m_renderThread.PushCommand(command);
	}

	void Renderer::SetUnorderedAccess(const TextureBuffer2DHandle& texture, U32 slot, U32 mip)
	{
		RenderCommand_SetUnorderedAccess* command = AllocateCommand<RenderCommand_SetUnorderedAccess>();
		command->texture = texture;
		command->slot = slot;
		command->mip = mip;

		RZE_COUNT_STATE_BIND(EStateKind::UnorderedAccess, slot, texture.m_buffer.get(), nullptr, mip);
		m_renderThread.PushCommand(command);
	}

	void Renderer::UnsetUnorderedAccess(U32 slot)
	{
		RenderCommand_UnsetUnorderedAccess* command = AllocateCommand<RenderCommand_UnsetUnorderedAccess>();
		command->slot = slot;

		RZE_COUNT_STATE_BIND(EStateKind::UnorderedAccess, slot, nullptr);
		m_renderThread.PushCommand(command);
	}

	void Renderer::Dispatch(U32 groupsX, U32 groupsY, U32 groupsZ)
	{
		RenderCommand_Dispatch* command = AllocateCommand<RenderCommand_Dispatch>();
		command->groupsX = groupsX;
		command->groupsY = groupsY;
		command->groupsZ = groupsZ;

		m_renderThread.PushCommand(command);
	}
}
