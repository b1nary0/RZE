#pragma once

#include <Rendering/RenderingDefines.h>
#include <Rendering/BufferHandle.h>
#include <Rendering/DrawCounts.h>
#include <Rendering/ShaderHandle.h>
#include <Rendering/StateTracker.h>
#include <Rendering/RenderCommand.h>

#include <Rendering/RenderThread.h>
#include <Rendering/Driver/GraphicsAPI.h>

#include <Utils/DebugUtils/DebugConfig.h>
#include <Utils/PrimitiveDefs.h>
#include <Utils/Memory/MemArena.h>
#include <Utils/Platform/Filepath.h>

#include <memory>
#include <vector>

class Vector2D;
class Vector4D;

namespace Rendering
{
	class IVertexBuffer;

	class UIFrameData;

	struct GFXDeviceOptions;
	struct GFXTextureBufferParams;
	struct TexelReadback;
	struct TextureReadback;
	struct ViewportParams;

	// How much memory each frame's render commands and their data take up in the command arena
	struct CommandArenaStats
	{
		// How much a frame can use before the rest comes from the heap
		size_t SizeBytes = 0;
		// How much the last frame handed to the render thread used. This can be more than SizeBytes because it includes
		// what came from the heap. The same goes for PeakBytes.
		size_t LastFrameBytes = 0;
		// The most a frame has used since Initialize
		size_t PeakBytes = 0;
	};

	// All static: the render thread and the UI's frame data are shared by the whole process
	class Renderer
	{
	public:
		Renderer() = delete;

	public:
		// windowHandle is the window's SDL_Window; deviceOptions say how the device is made (IGFXDevice::Initialize)
		static void Initialize(void* windowHandle, const GFXDeviceOptions& deviceOptions);
		static void Shutdown();

		// What this build draws with, e.g. for the window, which SDL makes differently for OpenGL. Known before Initialize.
		static EGraphicsAPI GetGraphicsAPI();

		// API for an entire frame (global state, etc)
		static void BeginFrame(const char* frameName);
		static void EndFrame();

		// API for a render pass (series of draw calls)
		static void Begin(const char* drawSetName);
		static void End();

#ifdef RZE_RENDER_STATS
		// Times what's recorded between them on the GPU, summed per id over each frame, in GetRenderThreadStats a few
		// frames later (GPUScopeTimesMS[id]). The ids are the caller's: RenderPipeline's stage indices. Scopes nest.
		static void BeginGPUScope(U32 id);
		static void EndGPUScope();
#endif

		static void DevicePresent();
		// Hands what's been recorded so far (e.g. uploads) to the render thread with no frame and no present, such as
		// while loading before the window shows. Like DevicePresent, returns once the render thread has taken it.
		static void Submit();
		// For display, e.g. in the Editor's status bar. Main thread only.
		static CommandArenaStats GetCommandArenaStats();

		static void HandleWindowResize(const Vector2D& newSize);

		// How many vertical blanks each present waits for: 0 presents at once (vsync off), 1 on every refresh (vsync on).
		// Takes effect from the next frame the render thread runs.
		static void SetSyncInterval(U32 interval);
#ifdef RZE_RENDER_STATS
		// Whether the GPU counts pipeline statistics, from the next frame the render thread begins, when they're on
		// demand (EGPUStatisticsMode::OnDemand). They cost GPU time, so only while something shows them. Ignored when
		// they're off or always on.
		static void SetGPUStatistics(bool count);
#endif
		// Blocks until the swap chain can queue another frame, which keeps at most two frames in flight, or until
		// timeoutMS passes (false), e.g. while the window is minimised. Call once per frame, before reading its input.
		static bool WaitForPresentSlot(U32 timeoutMS);
#ifdef RZE_RENDER_STATS
		// How much of each frame the render thread is busy
		static RenderThreadStats GetRenderThreadStats();
		// Draws recorded since the last call, then starts over. The UI's aren't counted. Main thread only.
		static DrawCounts TakeDrawCounts();
		// Draws recorded since TakeDrawCounts, without starting over, e.g. to count one stage's. Main thread only.
		static DrawCounts GetDrawCounts() { return m_drawCounts; }
#endif

		// Each UI frame, on the main thread, before ImGui::NewFrame: ImGui's renderer side of the new frame
		static void ImGuiNewFrame();

		static void ImGuiRender();
		// Keeps texture alive while the UI being drawn now is rendered, which goes on until a newer UI replaces it. ImGui
		// only holds a texture's view as a raw pointer, so call it for each texture the UI draws. Main thread only.
		static void KeepTextureForUI(const TextureBuffer2DHandle& texture);

	public:
		// Uploads vertices. The render thread frees them once it has made the buffer.
		static VertexBufferHandle CreateVertexBuffer(std::vector<float>&& vertices, U32 stride);
		// Created empty; contents are written with UpdateVertexBuffer()
		static VertexBufferHandle CreateDynamicVertexBuffer(size_t capacityBytes, U32 stride);
		// Uploads indices. The render thread frees them once it has made the buffer.
		static IndexBufferHandle CreateIndexBuffer(std::vector<U32>&& indices);
		static ConstantBufferHandle CreateConstantBuffer(void* data, size_t dataTypeSize, U32 alignment, size_t count);
		// Without contents, e.g. a render target
		static TextureBuffer2DHandle CreateTextureBuffer2D(const GFXTextureBufferParams& params);
		// Uploads texels, which are freed once the render thread has made the texture
		static TextureBuffer2DHandle CreateTextureBuffer2D(TexelBuffer&& texels, const GFXTextureBufferParams& params);
		
		static VertexShaderHandle CreateVertexShader(const Filepath& filepath, const ShaderInputLayout& inputLayout);
		static PixelShaderHandle CreatePixelShader(const Filepath& filepath);
		// Compiles CSMain as cs_5_0
		static ComputeShaderHandle CreateComputeShader(const Filepath& filepath);

		template <typename TType>
		static void UploadDataToBuffer(const ConstantBufferHandle& buffer, const void* data);
		// Overwrites a dynamic vertex buffer's contents. size must not exceed the buffer's capacity.
		static void UpdateVertexBuffer(const VertexBufferHandle& buffer, const void* data, size_t size);

		static void ReleaseVertexShader(VertexShaderHandle& shaderHandle);
		static void ReleasePixelShader(PixelShaderHandle& shaderHandle);
		static void ReleaseComputeShader(ComputeShaderHandle& shaderHandle);

		// Every slice of a texture array
		static void ClearDepthStencilBuffer(const TextureBuffer2DHandle& buffer);
		// One slice of a texture array (e.g. a cube map face), leaving the rest as they are
		static void ClearDepthStencilSlice(const TextureBuffer2DHandle& buffer, U32 slice);

	public:
		// Unbinds every colour and depth target, e.g. so a target can be read from next
		static void ClearRenderTargets();
		static void SetRenderTargetBackBuffer();
		// Binds only a depth buffer (no colour target), e.g. for shadow map rendering. slice picks one slice of a
		// texture array, e.g. a cube map face (GFXTextureBufferParams::ArraySize); 0 for a single texture.
		static void SetDepthTarget(const TextureBuffer2DHandle& depthTexture, U32 slice = 0);
		// Binds a single colour texture, optionally with a depth buffer
		static void SetColourTarget(const RenderTargetHandle& colourTarget);
		static void SetColourTarget(const RenderTargetHandle& colourTarget, const TextureBuffer2DHandle& depthTexture);

		// Fills the texture's mip chain from mip 0
		static void GenerateMips(const TextureBuffer2DHandle& texture);
		// The same for sliceCount of its slices from firstSlice alone (e.g. one cube of a cube array, 6 slices): the
		// work is by the slices done, so it's much cheaper than the whole of a big array
		static void GenerateMips(const TextureBuffer2DHandle& texture, U32 firstSlice, U32 sliceCount);
		// Copies every slice and mip of source into destination, which must have the same size, format, slices and mips
		static void CopyTexture(const TextureBuffer2DHandle& source, const TextureBuffer2DHandle& destination);
		// Copies a width x height rectangle of source's mip 0 (its first slice) to destination's, at destinationX,
		// destinationY. The two must have the same format.
		static void CopyTextureRegion(const TextureBuffer2DHandle& source, U32 sourceX, U32 sourceY, U32 width, U32 height,
			const TextureBuffer2DHandle& destination, U32 destinationX, U32 destinationY);
		// Copies the whole of one slice of source's mip 0 into one slice of destination's, which must have the same
		// size and format. Works for depth textures, which D3D only copies whole (e.g. a cube face of shadow depth).
		static void CopyTextureSlice(const TextureBuffer2DHandle& source, U32 sourceSlice, const TextureBuffer2DHandle& destination, U32 destinationSlice);
		// Copies one texel of a 4-byte-per-texel texture back to the CPU once the GPU has drawn it. The render
		// thread waits on the GPU for it, so keep it to occasional reads such as picking.
		static void ReadTexel(const TextureBuffer2DHandle& texture, U32 x, U32 y, std::shared_ptr<TexelReadback> result);
		// Copies the whole of a texture's most detailed mip back to the CPU once the GPU has drawn it: result is ready a
		// frame or more later. Nothing waits for the GPU, but each read makes its own staging copy, so keep it to small
		// textures or occasional reads.
		static void ReadTexture(const TextureBuffer2DHandle& texture, std::shared_ptr<TextureReadback> result);
		// Copies this frame back to the CPU as it will be presented, UI and all: RGBA8, rows top first. Read just
		// before DevicePresent puts it on the window, so whatever this frame draws is in it. Main thread.
		static void ReadBackBuffer(const std::shared_ptr<TextureReadback>& result);

		static void ClearRenderTarget(const RenderTargetHandle& renderTarget, const Vector4D& colour);

		static void SetViewport(const ViewportParams& viewportParams);
		
		static void SetInputLayout(const VertexShaderHandle& vertexShader);
		static void SetPrimitiveTopology(EPrimitiveTopology topologyType);
		// Reset to Default by every Begin()
		static void SetRasterizerState(ERasterizerState state);
		// Stays bound until changed, so set it back to Opaque after drawing
		static void SetBlendState(EBlendState state);
		// Stays bound until changed, so set it back to ReadWrite after drawing
		static void SetDepthState(EDepthState state);

		static void SetVertexShader(const VertexShaderHandle& vertexShader);
		static void SetPixelShader(const PixelShaderHandle& pixelShader);
		// Draws with no pixel shader, e.g. depth-only passes where nothing needs clipping
		static void UnsetPixelShader();

		static void SetConstantBufferVS(const ConstantBufferHandle& buffer, U32 bufferSlot);
		static void SetConstantBufferPS(const ConstantBufferHandle& buffer, U32 bufferSlot);

		static void SetVertexBuffer(const VertexBufferHandle& buffer, U32 bufferSlot);
		static void SetIndexBuffer(const IndexBufferHandle& buffer);

		static void SetTextureResource(const TextureBuffer2DHandle& texture, U32 textureSlot);
		static void UnsetTextureResource(U32 textureSlot);

		static void Draw(const VertexBufferHandle& vertexBuffer, size_t count);
		static void DrawIndexed(const IndexBufferHandle& indexBuffer);
		// instanceCount copies of the indexed geometry. Per-instance inputs (ShaderInputLayoutData's PER_INSTANCE) are
		// read from startInstance on, so one instance buffer can hold many draws' instances.
		static void DrawIndexedInstanced(const IndexBufferHandle& indexBuffer, U32 instanceCount, U32 startInstance);
		static void DrawFullScreenQuad();

	public:
		// Compute shaders have their own constant buffer, texture and sampler slots, apart from the pixel shader's.
		// Samplers match the pixel shader's: s0 comes with each texture, s1 is the shadow comparison sampler, s2 is
		// linear with clamped edges and s3 is point (nearest texel) with clamped edges.
		// D3D11 won't bind one texture both to be read (a texture slot) and to be written (a render target or an
		// unordered access slot): binding it one way silently unbinds it the other. Unset it from one before the other.
		static void SetComputeShader(const ComputeShaderHandle& computeShader);
		static void SetConstantBufferCS(const ConstantBufferHandle& buffer, U32 bufferSlot);
		static void SetTextureResourceCS(const TextureBuffer2DHandle& texture, U32 textureSlot);
		static void UnsetTextureResourceCS(U32 textureSlot);
		// Lets the compute shader write one mip of texture, every slice of it, as a RWTexture2D (or RWTexture2DArray for
		// an array) at register u<slot>. The texture must be made with bIsUnorderedAccess.
		static void SetUnorderedAccess(const TextureBuffer2DHandle& texture, U32 slot, U32 mip = 0);
		static void UnsetUnorderedAccess(U32 slot);
		// Runs the bound compute shader over groupsX x groupsY x groupsZ thread groups
		static void Dispatch(U32 groupsX, U32 groupsY = 1, U32 groupsZ = 1);

	private:
		// Makes a command in the producer arena. The render thread destroys it after running it.
		template <typename TCommand>
		static TCommand* AllocateCommand();
		// Copies size bytes of data into the producer arena and pads the copy with zeroes up to paddedSize. The copy lasts
		// as long as the frame's commands. Returns nullptr if data is nullptr.
		static void* CopyToCommandData(const void* data, size_t size, size_t paddedSize);
		// Hands what was recorded to the render thread, then swaps the arenas for the next frame's
		static void SubmitCommands();

#ifdef RZE_RENDER_STATS
		// Counts a bind of one of the slots StateTracker tracks, and whether it repeats what the slot had. Every set call
		// makes it through RZE_COUNT_STATE_BIND (Renderer.cpp). object is what's bound (nullptr for an unset), related and
		// detail what else the bind chooses (StateBinding).
		static void CountStateBind(EStateKind kind, U32 slot, const void* object, const void* related = nullptr, U64 detail = 0);
#endif
		static void InternalUploadDataToBuffer(const ConstantBufferHandle& buffer, const void* data, size_t dataSize);

	private:
		static RenderThread m_renderThread;
		// The producer arena holds the commands being recorded. The consumer arena holds the batch the render thread is
		// running, so it's only reset once that batch is done (SubmitCommands). Main thread only.
		static MemArena m_producerArena;
		static MemArena m_consumerArena;
		// The last UI frame's copy of ImGui's draw data, drawn again until ImGui begins a new frame
		static std::shared_ptr<UIFrameData> m_uiFrameData;
		// ImGui's frame count when m_uiFrameData was copied
		static int m_uiFrameNumber;
		// The textures the UI frame being drawn draws, which m_uiFrameData takes when it's copied
		static std::vector<TextureBuffer2DHandle> m_uiTextures;
#ifdef RZE_RENDER_STATS
		// Draws recorded since TakeDrawCounts()
		static DrawCounts m_drawCounts;
		// What the slots were last bound to in this pass (CountStateBind)
		static StateTracker m_stateTracker;
#endif
		// ReadBackBuffer's requests, which DevicePresent records before it presents
		static std::vector<std::shared_ptr<TextureReadback>> m_backBufferReadbacks;
	};

	template<typename TType>
	inline void Renderer::UploadDataToBuffer(const ConstantBufferHandle& buffer, const void* data)
	{
		InternalUploadDataToBuffer(buffer, data, sizeof(TType));
	}
}
