#include <Graphics/IndexBuffer.h>

#include <Rendering/Renderer.h>

#include <utility>

IndexBuffer::IndexBuffer()
{
}

void IndexBuffer::Initialize(std::vector<U32>&& indexData)
{
	m_gpuBuffer = Rendering::Renderer::CreateIndexBuffer(std::move(indexData));
}

