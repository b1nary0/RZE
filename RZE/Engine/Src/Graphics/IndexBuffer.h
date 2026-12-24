#pragma once

#include <Utils/PrimitiveDefs.h>

#include <Rendering/BufferHandle.h>

#include <vector>

class IndexBuffer
{
public:
	IndexBuffer();
	~IndexBuffer() = default;

public:
	// Uploads indexData to a new GPU buffer. The upload owns the data from here and frees it when it's done.
	void Initialize(std::vector<U32>&& indexData);

	const Rendering::IndexBufferHandle& GetPlatformObject() const { return m_gpuBuffer; }

private:
	Rendering::IndexBufferHandle m_gpuBuffer;
};
