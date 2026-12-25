#include <doctest/doctest.h>

#include <Graphics/MeshGeometry.h>

#include <Utils/Math/BoundingBox.h>

#include <TestDevice.h>

#include <vector>

namespace
{
	MeshVertex MakeVertex(const Vector3D& position)
	{
		MeshVertex vertex;
		vertex.Position = position;
		vertex.Normal = Vector3D(4.0f, 5.0f, 6.0f);
		vertex.Tangent = Vector3D(9.0f, 10.0f, 11.0f);
		vertex.UVData = Vector2D(7.0f, 8.0f);
		return vertex;
	}

	// One triangle. No corner holds the whole minimum or maximum, so its box needs every vertex.
	std::vector<MeshVertex> MakeTriangle()
	{
		return { MakeVertex(Vector3D(1.0f, 2.0f, 3.0f)), MakeVertex(Vector3D(-1.0f, 5.0f, 4.0f)), MakeVertex(Vector3D(2.0f, 3.0f, -6.0f)) };
	}

	const BoundingBox k_triangleBounds(Vector3D(-1.0f, 2.0f, -6.0f), Vector3D(2.0f, 5.0f, 4.0f));
}

TEST_CASE("Upload data holds a geometry's vertices as the shader reads them, its indices and its bounds")
{
	const MeshGeometry::UploadData data = MeshGeometry::BuildUploadData(MakeTriangle(), { 0, 1, 2 });

	// Position, normal, UV, tangent
	const std::vector<float> firstVertex = { 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f, 11.0f };
	REQUIRE(data.InterleavedVertices.size() == firstVertex.size() * 3);
	CHECK(std::vector<float>(data.InterleavedVertices.begin(), data.InterleavedVertices.begin() + firstVertex.size()) == firstVertex);
	CHECK(data.Indices == std::vector<U32>{ 0, 1, 2 });
	CHECK(data.Depth.Positions.size() == 3 * 3);
	CHECK(data.Depth.Indices.size() == 3);
	CHECK(data.Bounds == k_triangleBounds);
}

TEST_CASE("Upload data made from no vertices has the zero-sized bounds of an empty geometry")
{
	const MeshGeometry::UploadData data = MeshGeometry::BuildUploadData({}, {});

	CHECK(data.InterleavedVertices.empty());
	CHECK(data.Indices.empty());
	CHECK(data.Depth.Positions.empty());
	CHECK(data.Depth.Indices.empty());
	CHECK(data.Bounds == MeshGeometry().GetBounds());
}

TEST_SUITE("Real device")
{
	TEST_CASE("A geometry has the same bounds whether it uploads its own vertices or data built elsewhere")
	{
		if (!TestDevice::IsAvailable())
		{
			return;
		}
		ScopedTestRenderer renderer;

		MeshGeometry fromUploadData;
		fromUploadData.AllocateData(MeshGeometry::BuildUploadData(MakeTriangle(), { 0, 1, 2 }));
		CHECK(fromUploadData.GetBounds() == k_triangleBounds);

		MeshGeometry fromVertices;
		fromVertices.SetVertexData(MakeTriangle());
		fromVertices.SetIndexData(std::vector<U32>{ 0, 1, 2 });
		fromVertices.AllocateData();
		CHECK(fromVertices.GetBounds() == k_triangleBounds);
	}
}
