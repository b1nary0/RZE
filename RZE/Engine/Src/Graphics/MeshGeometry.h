#pragma once

#include <memory>
#include <string>
#include <vector>

#include <Utils/PrimitiveDefs.h>

#include <Utils/Math/BoundingBox.h>
#include <Utils/Math/Matrix4x4.h>
#include <Utils/Math/Vector2D.h>
#include <Utils/Math/Vector3D.h>

class IndexBuffer;
class VertexBuffer;

struct MeshVertex
{
	Vector3D Position;
	Vector3D Normal;
	Vector3D Tangent;
	Vector2D UVData;
};

// One draw of a mesh's sub-mesh geometry. The same geometry can be placed more than once (an instanced part
// in an FBX), each time with its own transform relative to the mesh.
struct MeshPlacement
{
	U32 GeometryIndex = 0;
	Matrix4x4 LocalTransform;
};

class MeshGeometry
{
public:
	MeshGeometry() = default;
	MeshGeometry(U32 vertexCount, U32 indexCount);
	~MeshGeometry();

	// What depth-only passes draw it from (DepthOnlyMeshBatches): the positions alone, welded, with their own indices
	// (MeshDepthGeometry)
	struct DepthData
	{
		// X, Y, Z of each vertex
		std::vector<float> Positions;
		std::vector<U32> Indices;
	};

	// Everything AllocateData needs, worked out from a geometry's vertices and indices (BuildUploadData)
	struct UploadData
	{
		// In the layout the vertex shader expects
		std::vector<float> InterleavedVertices;
		std::vector<U32> Indices;
		DepthData Depth;
		// As GetBounds
		BoundingBox Bounds { Vector3D(), Vector3D() };
	};

	// Pure CPU work that grows with the geometry; safe on any thread, so a load can do it on a worker
	static UploadData BuildUploadData(const std::vector<MeshVertex>& vertices, std::vector<U32>&& indices);

	// Creates the GPU vertex/index buffers, for drawing and for depth, then frees the CPU copies of the vertices and
	// indices: nothing reads them once they're uploaded. The bounds stay. Main thread only.
	void AllocateData();
	// As above, for a geometry with no vertices of its own, from data already built. The uploads own the data from
	// here, so nothing is copied and the cost doesn't grow with the geometry.
	void AllocateData(UploadData&& uploadData);

	// Building the geometry, before AllocateData; asserts after it
	void AddVertex(const MeshVertex& vertex);
	void AddIndex(U32 index);

	void SetName(const std::string& name);
	void SetVertexData(const std::vector<MeshVertex>& verts);
	void SetVertexData(std::vector<MeshVertex>&& verts);
	void SetIndexData(const std::vector<U32>& indices);
	void SetIndexData(std::vector<U32>&& indices);

	const std::string& GetName() const { return m_name; }

	// Object-space box around the vertices, kept up to date as they're added or set. Uploading data built elsewhere
	// takes its bounds. A zero-sized box at the origin with no vertices.
	const BoundingBox& GetBounds() const { return m_bounds; }

	const std::shared_ptr<VertexBuffer>& GetVertexBuffer() const;
	const std::shared_ptr<IndexBuffer>& GetIndexBuffer() const;

	// Binds its vertices and indices and draws them instanced: instanceCount instances from firstInstance in the
	// instance stream bound beside them. After AllocateData.
	void Draw(U32 instanceCount, U32 firstInstance) const;
	// The same, from the depth buffers: positions only, so for a pass whose vertex shader reads nothing else
	// (MeshInstanceFormats::DepthPosition). After AllocateData.
	void DrawDepth(U32 instanceCount, U32 firstInstance) const;

private:
	// Its vertices and indices are on the GPU, and the CPU copies are gone
	bool IsAllocated() const { return m_vertexBuffer != nullptr; }

private:
	std::string m_name;
	// Only until AllocateData uploads them
	std::vector<MeshVertex> m_vertices;
	BoundingBox m_bounds { Vector3D(), Vector3D() };
	// Only until AllocateData uploads them
	std::vector<U32> m_indices;

	std::shared_ptr<VertexBuffer> m_vertexBuffer;
	std::shared_ptr<IndexBuffer> m_indexBuffer;
	// The same triangles as DepthData has them
	std::shared_ptr<VertexBuffer> m_depthVertexBuffer;
	std::shared_ptr<IndexBuffer> m_depthIndexBuffer;
};