#include <Graphics/MeshGeometry.h>

#include <Graphics/IndexBuffer.h>
#include <Graphics/MeshDepthGeometry.h>
#include <Graphics/VertexBuffer.h>

#include <Rendering/Renderer.h>

#include <Utils/Math/Math.h>

#include <utility>

namespace
{
	struct TempDataLayoutStructure
	{
		Vector3D position;
		Vector3D normal;
		Vector2D uv;
		Vector3D tangent;
	};

	// A depth vertex is a position: X, Y, Z
	constexpr U32 k_depthPositionFloats = 3;

	// The box around vertices; a zero-sized box at the origin with none
	BoundingBox GetBoundsAround(const std::vector<MeshVertex>& vertices)
	{
		if (vertices.empty())
		{
			return BoundingBox(Vector3D(), Vector3D());
		}

		BoundingBox bounds;
		for (const MeshVertex& vertex : vertices)
		{
			bounds.Grow(vertex.Position);
		}
		return bounds;
	}

	// Vertices in the layout the vertex shader expects
	std::vector<float> BuildInterleavedVertices(const std::vector<MeshVertex>& vertices)
	{
		std::vector<float> vertexDataBuffer;
		vertexDataBuffer.reserve(vertices.size() * (sizeof(TempDataLayoutStructure) / sizeof(float)));
		for (const MeshVertex& vertex : vertices)
		{
			// #TODO
			// These copies are in a different order than how we write/read with the import pipeline
			for (int index = 0; index < 3; ++index)
			{
				vertexDataBuffer.push_back(vertex.Position[index]);
			}

			for (int index = 0; index < 3; ++index)
			{
				vertexDataBuffer.push_back(vertex.Normal[index]);
			}

			for (int index = 0; index < 2; ++index)
			{
				vertexDataBuffer.push_back(vertex.UVData[index]);
			}

			for (int index = 0; index < 3; ++index)
			{
				vertexDataBuffer.push_back(vertex.Tangent[index]);
			}
		}

		return vertexDataBuffer;
	}

	MeshGeometry::DepthData BuildDepthData(const std::vector<MeshVertex>& vertices, const std::vector<U32>& indices)
	{
		std::vector<Vector3D> positions;
		MeshGeometry::DepthData depthData;
		MeshDepthGeometry::Build(vertices, indices, positions, depthData.Indices);

		depthData.Positions.reserve(positions.size() * k_depthPositionFloats);
		for (const Vector3D& position : positions)
		{
			depthData.Positions.push_back(position.X());
			depthData.Positions.push_back(position.Y());
			depthData.Positions.push_back(position.Z());
		}
		return depthData;
	}

	void DrawBuffers(const VertexBuffer& vertexBuffer, const IndexBuffer& indexBuffer, U32 instanceCount, U32 firstInstance)
	{
		const Rendering::IndexBufferHandle& indices = indexBuffer.GetPlatformObject();
		Rendering::Renderer::SetVertexBuffer(vertexBuffer.GetPlatformObject(), 0);
		Rendering::Renderer::SetIndexBuffer(indices);
		Rendering::Renderer::DrawIndexedInstanced(indices, instanceCount, firstInstance);
	}
}

MeshGeometry::MeshGeometry(U32 vertexCount, U32 indexCount)
{
	m_vertices.reserve(vertexCount);
	m_indices.reserve(indexCount);
}

MeshGeometry::~MeshGeometry()
{
}

void MeshGeometry::AllocateData()
{
	UploadData uploadData = BuildUploadData(m_vertices, std::move(m_indices));
	// Not needed any more. The swap frees the memory, which clear() would keep.
	std::vector<MeshVertex>().swap(m_vertices);

	AllocateData(std::move(uploadData));
}

void MeshGeometry::AllocateData(UploadData&& uploadData)
{
	AssertMsg(m_vertices.empty(), "The geometry has vertices of its own, which this upload would leave out");
	AssertExpr(m_vertexBuffer == nullptr);
	AssertExpr(m_indexBuffer == nullptr);
	AssertExpr(m_depthVertexBuffer == nullptr);
	AssertExpr(m_depthIndexBuffer == nullptr);

	m_bounds = uploadData.Bounds;

	m_vertexBuffer = std::make_shared<VertexBuffer>();
	m_vertexBuffer->Initialize(std::move(uploadData.InterleavedVertices), sizeof(TempDataLayoutStructure));

	m_indexBuffer = std::make_shared<IndexBuffer>();
	m_indexBuffer->Initialize(std::move(uploadData.Indices));

	m_depthVertexBuffer = std::make_shared<VertexBuffer>();
	m_depthVertexBuffer->Initialize(std::move(uploadData.Depth.Positions), sizeof(float) * k_depthPositionFloats);

	m_depthIndexBuffer = std::make_shared<IndexBuffer>();
	m_depthIndexBuffer->Initialize(std::move(uploadData.Depth.Indices));
}

MeshGeometry::UploadData MeshGeometry::BuildUploadData(const std::vector<MeshVertex>& vertices, std::vector<U32>&& indices)
{
	UploadData uploadData;
	uploadData.InterleavedVertices = BuildInterleavedVertices(vertices);
	uploadData.Depth = BuildDepthData(vertices, indices);
	uploadData.Bounds = GetBoundsAround(vertices);
	uploadData.Indices = std::move(indices);
	return uploadData;
}

void MeshGeometry::AddVertex(const MeshVertex& vertex)
{
	AssertMsg(!IsAllocated(), "Vertices can't be added once the geometry is on the GPU");
	m_vertices.push_back(vertex);
	if (m_vertices.size() == 1)
	{
		m_bounds = BoundingBox(vertex.Position, vertex.Position);
	}
	else
	{
		m_bounds.Grow(vertex.Position);
	}
}

void MeshGeometry::AddIndex(U32 index)
{
	AssertMsg(!IsAllocated(), "Indices can't be added once the geometry is on the GPU");
	m_indices.push_back(index);
}

void MeshGeometry::SetName(const std::string& name)
{
	m_name = name;
}

void MeshGeometry::SetVertexData(const std::vector<MeshVertex>& verts)
{
	AssertMsg(!IsAllocated(), "Vertices can't be set once the geometry is on the GPU");
	m_vertices = verts;
	m_bounds = GetBoundsAround(m_vertices);
}

void MeshGeometry::SetVertexData(std::vector<MeshVertex>&& verts)
{
	AssertMsg(!IsAllocated(), "Vertices can't be set once the geometry is on the GPU");
	m_vertices = std::move(verts);
	m_bounds = GetBoundsAround(m_vertices);
}

void MeshGeometry::SetIndexData(const std::vector<U32>& indices)
{
	AssertMsg(!IsAllocated(), "Indices can't be set once the geometry is on the GPU");
	m_indices = indices;
}

void MeshGeometry::SetIndexData(std::vector<U32>&& indices)
{
	AssertMsg(!IsAllocated(), "Indices can't be set once the geometry is on the GPU");
	m_indices = std::move(indices);
}

const std::shared_ptr<VertexBuffer>& MeshGeometry::GetVertexBuffer() const
{
	return m_vertexBuffer;
}

const std::shared_ptr<IndexBuffer>& MeshGeometry::GetIndexBuffer() const
{
	return m_indexBuffer;
}

void MeshGeometry::Draw(U32 instanceCount, U32 firstInstance) const
{
	AssertExpr(IsAllocated());
	DrawBuffers(*m_vertexBuffer, *m_indexBuffer, instanceCount, firstInstance);
}

void MeshGeometry::DrawDepth(U32 instanceCount, U32 firstInstance) const
{
	AssertExpr(IsAllocated());
	DrawBuffers(*m_depthVertexBuffer, *m_depthIndexBuffer, instanceCount, firstInstance);
}
