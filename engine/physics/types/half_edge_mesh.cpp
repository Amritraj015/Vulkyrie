module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

module vulkyrie.physics.types.half_edge_mesh;

import std;
import vulkyrie.core.logger;

namespace Vulkyrie {

    void HalfEdgeMesh::ComputeHalfEdges() {
        VASSERT(!_faces.empty(), "ComputeHalfEdges requires at least one face.");
        VASSERT(!_vertices.empty(), "ComputeHalfEdges requires at least one vertex.");

        // These maps are only needed while the mesh is built. Their keys and values are half-edges, written as (start
        // vertex, end vertex).
        std::unordered_map<VertexPair, Edge> edgeMap;                 // All half-edges so far. The twin of (v1, v2) has the key (v2, v1).
        std::unordered_map<VertexPair, VertexPair> nextEdgeMap;       // The next half-edge of the same face, for example (v1, v2) to (v2, v3).
        std::unordered_map<VertexPair, size_t> edgeToIndexMap;        // The index of a half-edge in _edges.
        std::unordered_map<size_t, VertexPair> edgeIndexToKeyMap;     // The inverse of edgeToIndexMap.
        std::unordered_map<size_t, VertexPair> faceIndexToEdgeKeyMap; // One half-edge of each face.

        std::vector<VertexPair> currentFaceEdges;
        currentFaceEdges.reserve(_faces[0].FaceVertices.size());

        // An edge that belongs to only one face has no twin, so it is never added to _edges. The lookups at the end of
        // this function then throw std::out_of_range, which is why the mesh must be closed.

        for (size_t f = 0; f < _faces.size(); ++f) {
            Face &face = _faces[f];
            VertexPair firstEdgeKey(0, 0);

            for (size_t v = 0; v < face.FaceVertices.size(); ++v) {
                const size_t vertexOneIndex = face.FaceVertices[v];
                // Wrap around to vertex 0 for the last edge, closing the face loop.
                const size_t vertexTwoIndex = face.FaceVertices[v == face.FaceVertices.size() - 1 ? 0 : v + 1];
                const VertexPair vertexOneTwoPair(vertexOneIndex, vertexTwoIndex);

                Edge edge;
                edge.FaceIndex = f;
                edge.StartVertexIndex = vertexOneIndex;

                if (0 == v) {
                    // Remember the first edge of this face, because it comes after the last one.
                    firstEdgeKey = vertexOneTwoPair;
                } else {
                    // This edge comes after the previous one.
                    nextEdgeMap.emplace(currentFaceEdges[currentFaceEdges.size() - 1], vertexOneTwoPair);
                }

                if (v == face.FaceVertices.size() - 1) {
                    // The first edge of the face comes after the last one.
                    nextEdgeMap.emplace(vertexOneTwoPair, firstEdgeKey);
                }

                edgeMap.emplace(vertexOneTwoPair, edge);

                const VertexPair vertexTwoOnePair(vertexTwoIndex, vertexOneIndex);

                // Remember one edge of this face. emplace() doesn't replace an entry, so this is always the first edge.
                faceIndexToEdgeKeyMap.emplace(f, vertexOneTwoPair);

                // If the face on the other side of this edge was already visited, the twin of this half-edge is in the
                // map.
                auto itEdge = edgeMap.find(vertexTwoOnePair);

                if (itEdge != edgeMap.end()) {
                    // Both half-edges are known now, so add them to _edges one after the other.
                    const size_t edgeIndex = _edges.size();

                    // Each half-edge refers to the other one as its twin.
                    itEdge->second.TwinEdgeIndex = edgeIndex + 1;
                    edge.TwinEdgeIndex = edgeIndex;

                    // Store which half-edge is at which index.
                    edgeIndexToKeyMap.emplace(edgeIndex, vertexTwoOnePair);
                    edgeIndexToKeyMap.emplace(edgeIndex + 1, vertexOneTwoPair);

                    // Each of the two vertices needs one half-edge that starts at it.
                    _vertices[vertexOneIndex].EdgeIndex = edgeIndex + 1;
                    _vertices[vertexTwoIndex].EdgeIndex = edgeIndex;

                    edgeToIndexMap.emplace(vertexOneTwoPair, edgeIndex + 1);
                    edgeToIndexMap.emplace(vertexTwoOnePair, edgeIndex);

                    _edges.push_back(itEdge->second);
                    _edges.push_back(edge);
                }

                currentFaceEdges.push_back(vertexOneTwoPair);
            }

            currentFaceEdges.clear();
        }

        // Find the index of the half-edge that comes next for each half-edge. nextEdgeMap contains its two vertices,
        // and edgeToIndexMap contains its index.
        for (size_t i = 0; i < _edges.size(); ++i) {
            _edges[i].NextEdgeIndex = edgeToIndexMap.at(nextEdgeMap.at(edgeIndexToKeyMap.at(i)));
        }

        // Find the index of one half-edge for each face.
        for (size_t i = 0; i < _faces.size(); ++i) {
            _faces[i].EdgeIndex = edgeToIndexMap.at(faceIndexToEdgeKeyMap.at(i));
        }
    }

} // namespace Vulkyrie
