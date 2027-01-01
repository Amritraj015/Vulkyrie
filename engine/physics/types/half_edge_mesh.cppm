module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.types.half_edge_mesh;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types.pair;

export namespace Vulkyrie {

    /** @brief A closed polyhedron mesh, stored as half-edges.
     *
     * Each edge of the mesh is split into two half-edges with opposite directions. Each of them belongs to one of the
     * two faces that share the edge. Half-edges refer to each other by index, so the next half-edge of a face, the face
     * on the other side and the half-edges around a vertex are all found in constant time.
     *
     * Add all vertices and faces first, then call `ComputeHalfEdges()` once. The mesh must be closed, which means that
     * exactly two faces share each edge. */
    class HalfEdgeMesh final {
    public:
        /** @brief A half-edge, given by the indices of its start vertex and its end vertex. It is the key of the maps
         * that ComputeHalfEdges() uses. */
        using VertexPair = Pair<size_t, size_t>;

        /** @brief A half-edge, which is one direction of an edge. `TwinEdgeIndex` refers to the other direction. The
         * half-edges of a face are in counter-clockwise order. */
        struct Edge final {
            /** @brief The index of the vertex where this half-edge starts. */
            size_t StartVertexIndex;

            /** @brief The index of the twin, which is the half-edge with the opposite direction. It belongs to the
             * adjacent face. */
            size_t TwinEdgeIndex;

            /** @brief The index of the face that this half-edge belongs to. */
            size_t FaceIndex;

            /** @brief The index of the next half-edge of the same face, in counter-clockwise order. */
            size_t NextEdgeIndex;
        };

        /** @brief A face of the mesh. To visit all of its half-edges, start at `EdgeIndex` and follow `NextEdgeIndex`
         * until you are back at the start. */
        struct Face final {
            /** @brief The indices of the vertices of this face, in counter-clockwise order. */
            std::vector<size_t> FaceVertices;

            /** @brief The index of one half-edge of this face. */
            size_t EdgeIndex;

            /** @brief Creates a face.
             * @param faceVertices The indices of the vertices of this face, in counter-clockwise order.
             */
            Face(const std::vector<size_t> &faceVertices)
                : FaceVertices(faceVertices)
                , EdgeIndex(0) {
            }
        };

        /** @brief A vertex of the mesh. To visit all half-edges that start at it, start at `EdgeIndex` and repeatedly
         * go to the next half-edge of the twin. */
        struct Vertex final {
            /** @brief The index of this vertex in the caller's array of positions. */
            size_t VertexIndex;

            /** @brief The index of one half-edge that starts at this vertex. */
            size_t EdgeIndex;

            /** @brief Creates a vertex.
             * @param vertexIndex The index of this vertex in the caller's array of positions.
             */
            Vertex(size_t vertexIndex)
                : VertexIndex(vertexIndex)
                , EdgeIndex(0) {
            }
        };

        /** @brief Creates an empty mesh and reserves memory for it.
         * @param faceCount The expected number of faces.
         * @param vertexCount The expected number of vertices.
         * @param edgeCount The expected number of half-edges, which is twice the number of edges.
         */
        HalfEdgeMesh(const size_t faceCount, const size_t vertexCount, const size_t edgeCount) {
            _faces.reserve(faceCount);
            _vertices.reserve(vertexCount);
            _edges.reserve(edgeCount);
        }

        /** @brief Default destructor. */
        ~HalfEdgeMesh() = default;

        /** @brief Creates the half-edges from the vertices and faces, and connects them. Call it once, after all calls
         * to `AddVertex()` and `AddFace()`. The mesh must be closed, because an edge that belongs to only one face
         * makes this function throw std::out_of_range. */
        void ComputeHalfEdges();

        /** @brief Adds a vertex to the mesh.
         * @param vertexIndex The index of this vertex in the caller's array of positions.
         * @returns The index of the new vertex in this mesh.
         */
        [[nodiscard]] VE_INLINE size_t AddVertex(size_t vertexIndex) {
            _vertices.emplace_back(vertexIndex);

            return _vertices.size() - 1;
        }

        /** @brief Adds a face to the mesh.
         * @param faceVertices The indices of the vertices of the face, in counter-clockwise order.
         */
        VE_INLINE void AddFace(const std::vector<size_t> &faceVertices) {
            _faces.emplace_back(faceVertices);
        }

        /** @brief Returns the number of faces in the mesh.
         * @returns The number of faces.
         */
        [[nodiscard]] VE_INLINE size_t GetFaceCount() const {
            return _faces.size();
        }

        /** @brief Returns the number of half-edges in the mesh, which is twice the number of edges.
         * @returns The number of half-edges.
         */
        [[nodiscard]] VE_INLINE size_t GetHalfEdgeCount() const {
            return _edges.size();
        }

        /** @brief Returns the number of vertices in the mesh.
         * @returns The number of vertices.
         */
        [[nodiscard]] VE_INLINE size_t GetVertexCount() const {
            return _vertices.size();
        }

        /** @brief Returns a face.
         * @param faceIndex The index of the face.
         * @returns A const reference to the face.
         */
        [[nodiscard]] VE_INLINE const Face &GetFace(size_t faceIndex) const {
            VASSERT(faceIndex < _faces.size(), "Face index should be within the bounds of the number of faces in the half-edge mesh.");

            return _faces[faceIndex];
        }

        /** @brief Returns a half-edge.
         * @param edgeIndex The index of the half-edge.
         * @returns A const reference to the half-edge.
         */
        [[nodiscard]] VE_INLINE const Edge &GetHalfEdge(size_t edgeIndex) const {
            VASSERT(edgeIndex < _edges.size(), "Edge index should be within the bounds of the number of edges in the half-edge mesh.");

            return _edges[edgeIndex];
        }

        [[nodiscard]] VE_INLINE const std::vector<HalfEdgeMesh::Edge> &GetHalfEdges() const {
            return _edges;
        }

        /** @brief Returns a vertex.
         * @param vertexIndex The index of the vertex.
         * @returns A const reference to the vertex.
         */
        [[nodiscard]] VE_INLINE const Vertex &GetVertex(size_t vertexIndex) const {
            VASSERT(vertexIndex < _vertices.size(), "Vertex index should be within the bounds of the number of vertices in the half-edge mesh.");

            return _vertices[vertexIndex];
        }

    private:
        /** @brief All half-edges of the mesh. `ComputeHalfEdges()` creates them. */
        std::vector<HalfEdgeMesh::Edge> _edges;

        /** @brief All faces of the mesh. */
        std::vector<HalfEdgeMesh::Face> _faces;

        /** @brief All vertices of the mesh. */
        std::vector<HalfEdgeMesh::Vertex> _vertices;
    };

} // namespace Vulkyrie
