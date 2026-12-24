#pragma once

#include <Rendering/Rendering.h>
#include <Rendering/BufferHandle.h>
#include <Rendering/ShaderHandle.h>
#include <Rendering/TexelBuffer.h>
#include <Rendering/TexelReadback.h>
#include <Rendering/TextureReadback.h>
#include <Rendering/Driver/ShaderTypes.h>
#include <Rendering/Driver/GFXBuffer.h>

#include <Utils/DebugUtils/DebugConfig.h>
#include <Utils/PrimitiveDefs.h>
#include <Utils/Math/Vector2D.h>
#include <Utils/Math/Vector4D.h>
#include <Utils/Platform/Filepath.h>

#include <memory>
#include <vector>


namespace Rendering
{
	class UIFrameData;

	enum class RenderCommandType
	{
		Unset = 0,
		ImGuiRender,
		BeginFrame = 400,
		EndFrame,
		Begin,
		End,
		DevicePresent,
		HandleWindowResize,
		SetSyncInterval,
#ifdef RZE_RENDER_STATS
		BeginGPUScope,
		EndGPUScope,
		SetGPUStatistics,
#endif
		CreateVertexBuffer = 500,
		CreateIndexBuffer,
		CreateConstantBuffer,
		CreateTextureBuffer2D,
		CreateVertexShader,
		CreatePixelShader,
		CreateComputeShader,
		UploadDataToBuffer,
		UpdateVertexBuffer,
		ReleaseVertexShader,
		ReleasePixelShader,
		ReleaseComputeShader,
		ClearDepthStencilBuffer,
		ClearRenderTargets,
		SetRenderTargetBackBuffer,
		SetDepthTarget,
		SetColourTarget,
		GenerateMips,
		CopyTexture,
		CopyTextureRegion,
		CopyTextureSlice,
		ClearRenderTarget,
		SetViewport,
		SetInputLayout,
		SetPrimitiveTopology,
		SetRasterizerState,
		SetBlendState,
		SetDepthState,
		SetVertexShader,
		SetPixelShader,
		UnsetPixelShader,
		SetComputeShader,
		SetConstantBufferVS,
		SetConstantBufferPS,
		SetConstantBufferCS,
		SetVertexBuffer,
		SetIndexBuffer,
		SetTextureResource,
		UnsetTextureResource,
		SetTextureResourceCS,
		UnsetTextureResourceCS,
		SetUnorderedAccess,
		UnsetUnorderedAccess,
		Draw,
		DrawIndexed,
		DrawIndexedInstanced,
		DrawFullScreenQuad,
		Dispatch,
		ReadTexel,
		ReadTexture,
		ReadBackBuffer
	};

	// @todo a dummy class for storing these all separately just to prove out system.
	// doubt it needs to be inherited just for storage but i dont wanna think about it atm
	struct RenderCommand
	{
		virtual ~RenderCommand() = default;

		RenderCommandType type;
	};

	struct RenderCommand_ImGuiRender : RenderCommand
	{
		RenderCommand_ImGuiRender() { type = RenderCommandType::ImGuiRender; }

		// Shared with Renderer, which reuses it on frames without a UI update
		std::shared_ptr<UIFrameData> uiFrameData;
	};

	struct RenderCommand_BeginFrame : RenderCommand
	{
		RenderCommand_BeginFrame() { type = RenderCommandType::BeginFrame; }

		const char* frameName = nullptr;
	};

	struct RenderCommand_EndFrame : RenderCommand
	{
		RenderCommand_EndFrame() { type = RenderCommandType::EndFrame; }
	};

	struct RenderCommand_Begin : RenderCommand
	{
		RenderCommand_Begin() { type = RenderCommandType::Begin; }

		const char* drawSetName = nullptr;
	};

	struct RenderCommand_End : RenderCommand
	{
		RenderCommand_End() { type = RenderCommandType::End; }
	};

#ifdef RZE_RENDER_STATS
	struct RenderCommand_BeginGPUScope : RenderCommand
	{
		RenderCommand_BeginGPUScope() { type = RenderCommandType::BeginGPUScope; }

		U32 id = 0;
	};

	struct RenderCommand_EndGPUScope : RenderCommand
	{
		RenderCommand_EndGPUScope() { type = RenderCommandType::EndGPUScope; }
	};
#endif

	struct RenderCommand_DevicePresent : RenderCommand
	{
		RenderCommand_DevicePresent() { type = RenderCommandType::DevicePresent; }
	};

	struct RenderCommand_HandleWindowResize : RenderCommand
	{
		RenderCommand_HandleWindowResize() { type = RenderCommandType::HandleWindowResize; }

		Vector2D size;
	};

	struct RenderCommand_SetSyncInterval : RenderCommand
	{
		RenderCommand_SetSyncInterval() { type = RenderCommandType::SetSyncInterval; }

		U32 interval = 0;
	};

#ifdef RZE_RENDER_STATS
	struct RenderCommand_SetGPUStatistics : RenderCommand
	{
		RenderCommand_SetGPUStatistics() { type = RenderCommandType::SetGPUStatistics; }

		bool count = false;
	};
#endif

	struct RenderCommand_CreateVertexBuffer : RenderCommand
	{
		RenderCommand_CreateVertexBuffer() { type = RenderCommandType::CreateVertexBuffer; }

		// Empty for a dynamic buffer. Freed with the command after it runs.
		std::vector<float> vertices;
		size_t capacityBytes = 0;
		U32 stride = 0;
		bool isDynamic = false;
		std::shared_ptr<IVertexBuffer> bufferPtr = nullptr;
	};

	struct RenderCommand_CreateIndexBuffer : RenderCommand
	{
		RenderCommand_CreateIndexBuffer() { type = RenderCommandType::CreateIndexBuffer; }

		// Freed with the command after it runs
		std::vector<U32> indices;
		std::shared_ptr<IIndexBuffer> bufferPtr = nullptr;
	};

	struct RenderCommand_CreateConstantBuffer : RenderCommand
	{
		RenderCommand_CreateConstantBuffer() { type = RenderCommandType::CreateConstantBuffer; }

		size_t dataTypeSize = 0;
		size_t count = 0;
		void* data = nullptr;
		std::shared_ptr<IConstantBuffer> bufferPtr = nullptr;
	};

	struct RenderCommand_CreateTextureBuffer2D : RenderCommand
	{
		RenderCommand_CreateTextureBuffer2D() { type = RenderCommandType::CreateTextureBuffer2D; }

		GFXTextureBufferParams params;
		// Empty for a texture made without contents, e.g. a render target. Freed with the command, once it's run.
		TexelBuffer texels;
		std::shared_ptr<ITextureBuffer2D> bufferPtr = nullptr;
	};

	struct RenderCommand_CreateVertexShader : RenderCommand
	{
		RenderCommand_CreateVertexShader() { type = RenderCommandType::CreateVertexShader; }

		Filepath filepath;
		ShaderInputLayout shaderInputLayout;
		std::shared_ptr<IVertexShader> bufferPtr = nullptr;
	};

	struct RenderCommand_CreatePixelShader : RenderCommand
	{
		RenderCommand_CreatePixelShader() { type = RenderCommandType::CreatePixelShader; }

		Filepath filepath;
		std::shared_ptr<IPixelShader> bufferPtr = nullptr;
	};

	struct RenderCommand_CreateComputeShader : RenderCommand
	{
		RenderCommand_CreateComputeShader() { type = RenderCommandType::CreateComputeShader; }

		Filepath filepath;
		std::shared_ptr<IComputeShader> bufferPtr = nullptr;
	};

	struct RenderCommand_UploadDataToBuffer : RenderCommand
	{
		RenderCommand_UploadDataToBuffer() { type = RenderCommandType::UploadDataToBuffer; }

		const void* data = nullptr;
		ConstantBufferHandle bufferHandle;
	};

	struct RenderCommand_UpdateVertexBuffer : RenderCommand
	{
		RenderCommand_UpdateVertexBuffer() { type = RenderCommandType::UpdateVertexBuffer; }

		const void* data = nullptr;
		size_t size = 0;
		VertexBufferHandle bufferHandle;
	};

	struct RenderCommand_ReleaseVertexShader : RenderCommand
	{
		RenderCommand_ReleaseVertexShader() { type = RenderCommandType::ReleaseVertexShader; }

		VertexShaderHandle shaderHandle;
	};

	struct RenderCommand_ReleasePixelShader : RenderCommand
	{
		RenderCommand_ReleasePixelShader() { type = RenderCommandType::ReleasePixelShader; }

		PixelShaderHandle shaderHandle;
	};

	struct RenderCommand_ReleaseComputeShader : RenderCommand
	{
		RenderCommand_ReleaseComputeShader() { type = RenderCommandType::ReleaseComputeShader; }

		ComputeShaderHandle shaderHandle;
	};

	struct RenderCommand_ClearDepthStencilBuffer : RenderCommand
	{
		RenderCommand_ClearDepthStencilBuffer() { type = RenderCommandType::ClearDepthStencilBuffer; }

		TextureBuffer2DHandle bufferHandle;
		// Every slice of a texture array, or only slice
		bool bEverySlice = true;
		U32 slice = 0;
	};

	struct RenderCommand_ClearRenderTargets : RenderCommand
	{
		RenderCommand_ClearRenderTargets() { type = RenderCommandType::ClearRenderTargets; }
	};

	struct RenderCommand_SetRenderTargetBackBuffer : RenderCommand
	{
		RenderCommand_SetRenderTargetBackBuffer() { type = RenderCommandType::SetRenderTargetBackBuffer; }
	};

	struct RenderCommand_SetDepthTarget : RenderCommand
	{
		RenderCommand_SetDepthTarget() { type = RenderCommandType::SetDepthTarget; }

		TextureBuffer2DHandle depthTexture;
		// Which slice of a texture array; 0 for a single texture
		U32 slice = 0;
	};

	struct RenderCommand_SetColourTarget : RenderCommand
	{
		RenderCommand_SetColourTarget() { type = RenderCommandType::SetColourTarget; }

		RenderTargetHandle colourTarget;
		TextureBuffer2DHandle depthTexture;
		bool hasDepth = false;
	};

	struct RenderCommand_GenerateMips : RenderCommand
	{
		RenderCommand_GenerateMips() { type = RenderCommandType::GenerateMips; }

		TextureBuffer2DHandle texture;
		// The slices to fill the mips of; 0 slices for all of them
		U32 firstSlice = 0;
		U32 sliceCount = 0;
	};

	struct RenderCommand_CopyTexture : RenderCommand
	{
		RenderCommand_CopyTexture() { type = RenderCommandType::CopyTexture; }

		TextureBuffer2DHandle source;
		TextureBuffer2DHandle destination;
	};

	struct RenderCommand_CopyTextureRegion : RenderCommand
	{
		RenderCommand_CopyTextureRegion() { type = RenderCommandType::CopyTextureRegion; }

		TextureBuffer2DHandle source;
		U32 sourceX = 0;
		U32 sourceY = 0;
		U32 width = 0;
		U32 height = 0;
		TextureBuffer2DHandle destination;
		U32 destinationX = 0;
		U32 destinationY = 0;
	};

	struct RenderCommand_CopyTextureSlice : RenderCommand
	{
		RenderCommand_CopyTextureSlice() { type = RenderCommandType::CopyTextureSlice; }

		TextureBuffer2DHandle source;
		U32 sourceSlice = 0;
		TextureBuffer2DHandle destination;
		U32 destinationSlice = 0;
	};

	struct RenderCommand_ReadTexel : RenderCommand
	{
		RenderCommand_ReadTexel() { type = RenderCommandType::ReadTexel; }

		TextureBuffer2DHandle texture;
		U32 x = 0;
		U32 y = 0;
		std::shared_ptr<TexelReadback> result;
	};

	struct RenderCommand_ReadTexture : RenderCommand
	{
		RenderCommand_ReadTexture() { type = RenderCommandType::ReadTexture; }

		TextureBuffer2DHandle texture;
		std::shared_ptr<TextureReadback> result;
	};

	struct RenderCommand_ReadBackBuffer : RenderCommand
	{
		RenderCommand_ReadBackBuffer() { type = RenderCommandType::ReadBackBuffer; }

		std::shared_ptr<TextureReadback> result;
	};

	struct RenderCommand_ClearRenderTarget : RenderCommand
	{
		RenderCommand_ClearRenderTarget() { type = RenderCommandType::ClearRenderTarget; }

		RenderTargetHandle renderTarget;
		Vector4D colour;
	};
	
	struct RenderCommand_SetViewport : RenderCommand
	{
		RenderCommand_SetViewport() { type = RenderCommandType::SetViewport; }

		ViewportParams params;
	};

	struct RenderCommand_SetInputLayout : RenderCommand
	{
		RenderCommand_SetInputLayout() { type = RenderCommandType::SetInputLayout; }

		VertexShaderHandle shaderHandle;
	};

	struct RenderCommand_SetPrimitiveTopology : RenderCommand
	{
		RenderCommand_SetPrimitiveTopology() { type = RenderCommandType::SetPrimitiveTopology; }

		EPrimitiveTopology topology;
	};

	struct RenderCommand_SetRasterizerState : RenderCommand
	{
		RenderCommand_SetRasterizerState() { type = RenderCommandType::SetRasterizerState; }

		ERasterizerState state;
	};

	struct RenderCommand_SetBlendState : RenderCommand
	{
		RenderCommand_SetBlendState() { type = RenderCommandType::SetBlendState; }

		EBlendState state;
	};

	struct RenderCommand_SetDepthState : RenderCommand
	{
		RenderCommand_SetDepthState() { type = RenderCommandType::SetDepthState; }

		EDepthState state;
	};

	struct RenderCommand_SetVertexShader : RenderCommand
	{
		RenderCommand_SetVertexShader() { type = RenderCommandType::SetVertexShader; }

		VertexShaderHandle shaderHandle;
	};

	struct RenderCommand_SetPixelShader : RenderCommand
	{
		RenderCommand_SetPixelShader() { type = RenderCommandType::SetPixelShader; }

		PixelShaderHandle shaderHandle;
	};

	struct RenderCommand_UnsetPixelShader : RenderCommand
	{
		RenderCommand_UnsetPixelShader() { type = RenderCommandType::UnsetPixelShader; }
	};

	struct RenderCommand_SetComputeShader : RenderCommand
	{
		RenderCommand_SetComputeShader() { type = RenderCommandType::SetComputeShader; }

		ComputeShaderHandle shaderHandle;
	};

	struct RenderCommand_SetConstantBufferVS : RenderCommand
	{
		RenderCommand_SetConstantBufferVS() { type = RenderCommandType::SetConstantBufferVS; }

		ConstantBufferHandle bufferHandle;
		U32 bufferSlot;
	};

	struct RenderCommand_SetConstantBufferPS : RenderCommand
	{
		RenderCommand_SetConstantBufferPS() { type = RenderCommandType::SetConstantBufferPS; }

		ConstantBufferHandle bufferHandle;
		U32 bufferSlot;
	};

	struct RenderCommand_SetConstantBufferCS : RenderCommand
	{
		RenderCommand_SetConstantBufferCS() { type = RenderCommandType::SetConstantBufferCS; }

		ConstantBufferHandle bufferHandle;
		U32 bufferSlot;
	};

	struct RenderCommand_SetVertexBuffer : RenderCommand
	{
		RenderCommand_SetVertexBuffer() { type = RenderCommandType::SetVertexBuffer; }

		VertexBufferHandle bufferHandle;
		U32 bufferSlot;
	};

	struct RenderCommand_SetIndexBuffer : RenderCommand
	{
		RenderCommand_SetIndexBuffer() { type = RenderCommandType::SetIndexBuffer; }

		IndexBufferHandle bufferHandle;
	};

	struct RenderCommand_SetTextureResource : RenderCommand
	{
		RenderCommand_SetTextureResource() { type = RenderCommandType::SetTextureResource; }

		TextureBuffer2DHandle bufferHandle;
		U32 bufferSlot;
	};

	struct RenderCommand_UnsetTextureResource : RenderCommand
	{
		RenderCommand_UnsetTextureResource() { type = RenderCommandType::UnsetTextureResource; }

		U32 textureSlot;
	};

	struct RenderCommand_SetTextureResourceCS : RenderCommand
	{
		RenderCommand_SetTextureResourceCS() { type = RenderCommandType::SetTextureResourceCS; }

		TextureBuffer2DHandle bufferHandle;
		U32 bufferSlot;
	};

	struct RenderCommand_UnsetTextureResourceCS : RenderCommand
	{
		RenderCommand_UnsetTextureResourceCS() { type = RenderCommandType::UnsetTextureResourceCS; }

		U32 textureSlot;
	};

	struct RenderCommand_SetUnorderedAccess : RenderCommand
	{
		RenderCommand_SetUnorderedAccess() { type = RenderCommandType::SetUnorderedAccess; }

		TextureBuffer2DHandle texture;
		U32 slot = 0;
		U32 mip = 0;
	};

	struct RenderCommand_UnsetUnorderedAccess : RenderCommand
	{
		RenderCommand_UnsetUnorderedAccess() { type = RenderCommandType::UnsetUnorderedAccess; }

		U32 slot = 0;
	};

	struct RenderCommand_Draw : RenderCommand
	{
		RenderCommand_Draw() { type = RenderCommandType::Draw; }

		VertexBufferHandle vertexBuffer;
		size_t count;
	};

	struct RenderCommand_DrawIndexed : RenderCommand
	{
		RenderCommand_DrawIndexed() { type = RenderCommandType::DrawIndexed; }

		IndexBufferHandle indexBuffer;
	};

	struct RenderCommand_DrawIndexedInstanced : RenderCommand
	{
		RenderCommand_DrawIndexedInstanced() { type = RenderCommandType::DrawIndexedInstanced; }

		IndexBufferHandle indexBuffer;
		U32 instanceCount;
		U32 startInstance;
	};

	struct RenderCommand_DrawFullScreenQuad : RenderCommand
	{
		RenderCommand_DrawFullScreenQuad() { type = RenderCommandType::DrawFullScreenQuad; }
	};

	struct RenderCommand_Dispatch : RenderCommand
	{
		RenderCommand_Dispatch() { type = RenderCommandType::Dispatch; }

		// Thread groups along each axis
		U32 groupsX = 1;
		U32 groupsY = 1;
		U32 groupsZ = 1;
	};
}