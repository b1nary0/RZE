#include <Graphics/VertexBuffer.h>

#include <Rendering/Renderer.h>

#include <utility>

VertexBuffer::VertexBuffer()
{
}

VertexBuffer::~VertexBuffer()
{
}

void VertexBuffer::Initialize(std::vector<float>&& vertexData, U32 stride)
{
	m_gpuBuffer = Rendering::Renderer::CreateVertexBuffer(std::move(vertexData), stride);
}
