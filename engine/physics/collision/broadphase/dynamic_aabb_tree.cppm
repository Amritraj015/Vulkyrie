module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.physics.collision.broadphase.dynamic_aabb_tree;

import std;
import glm;
import vulkyrie.core.logger;
import vulkyrie.core.types.pair;
import vulkyrie.physics.physics_constants;
import vulkyrie.physics.collision.shapes.aabb;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief A node of the dynamic AABB tree. A leaf represents an object in the world and holds the caller's data. An
     * internal node has two children and only groups them for faster queries. */
    struct AABBTreeNode final {
        /** @brief Creates a free node: its AABB has no size, it has no children, and its height is -1. */
        AABBTreeNode();

        /** @brief The bounds of the node. In a leaf, this is the object's AABB after it was inflated. In an internal
         * node, it encloses the AABBs of all leaves below it. */
        Vulkyrie::AABB AABB;

        union {
            /** @brief The indices of the left and the right child of an internal node. A leaf has no children and uses
             * this memory for its data. */
            u32 Children[2];

            /** @brief The data that the caller stored with a leaf. Internal nodes don't have it. */
            size_t Data;

            /** @brief The pointer that the caller stored with a leaf, as an alternative to Data. The object that it
             * points to must live as long as the leaf is in the tree. Internal nodes don't have it. */
            void *DataPtr;
        };

        union {
            /** @brief The index of the parent, or AABB_TREE_NULL_NODE in the root. */
            u32 ParentNodeIndex;

            /** @brief The index of the next node in the list of free nodes. Only free nodes use it, and the last one
             * holds AABB_TREE_NULL_NODE. */
            u32 NextNodeIndex;
        };

        /** @brief The height of the node. It is 0 in a leaf, greater than 0 in an internal node and -1 in a free node.
         * The balancing compares the heights of sibling nodes. */
        i32 Height;

        /** @brief Checks if this node is a leaf, which means that it represents an object in the world.
         * @returns True if the height is 0, false otherwise. */
        [[nodiscard]] VE_INLINE bool IsLeaf() const {
            return Height == 0;
        }
    };

    /** @brief A tree of axis-aligned bounding boxes (AABBs) for broad-phase collision detection. It finds the objects
     * whose boxes overlap without comparing every object with every other one. Objects can be added, removed and moved
     * at any time, and the tree is never rebuilt as a whole.
     * Each leaf holds an object's AABB, and each internal node holds the AABB that encloses its two children. A query
     * therefore skips a whole subtree if it doesn't overlap the subtree's AABB.
     * The AABBs of the leaves are "fat", which means that they are slightly larger than the objects. The tree only has
     * to change when an object leaves its fat AABB, so small movements cost almost nothing. In return, a query also
     * reports some objects that are only close to each other. */
    class DynamicAABBTree final {
    public:
        /** @brief Creates an empty tree.
         * @param inflationPercentage How much larger the fat AABB of a leaf is than the AABB of its object. A larger
         * value means fewer updates of the tree, but also more pairs that don't really overlap. With 0.1, every side
         * moves outward by 10% of the box's length along that axis.
         * @param initialNodeCapacity The number of nodes to allocate up front. The tree allocates more nodes when they
         * are used up. */
        DynamicAABBTree(f32 inflationPercentage = AABB_TREE_DEFAULT_INFLATION_PERCENTAGE, size_t initialNodeCapacity = AABB_TREE_DEFAULT_INITIAL_NODE_CAPACITY);

        VE_DELETE_MOVE_AND_COPY(DynamicAABBTree);

        /** @brief Destructor for the DynamicAABBTree class. */
        ~DynamicAABBTree() = default;

        /** @brief Adds an object to the tree. Its AABB is inflated by the tree's inflation percentage.
         * @param aabb The AABB of the object.
         * @param data The data to store with the object. GetNodeData() returns it.
         * @returns The index of the object's leaf, which identifies the object in all other calls. */
        VE_INLINE u32 AddObject(const AABB &aabb, size_t data) {
            // Take a node from the free list.
            const u32 nodeIndex = allocateNode();
            const auto idx = static_cast<size_t>(nodeIndex);

            // Inflate the AABB, so that the object can move a little before the tree has to be updated.
            const glm::vec3 inflation(aabb.GetExtents() * _inflationPercentage);
            _nodes[idx].AABB.SetMinMax(aabb.GetMin() - inflation, aabb.GetMax() + inflation);

            // Set the height of the new leaf node to 0.
            _nodes[idx].Height = 0;

            // Store the user-defined data in the node.
            _nodes[idx].Data = data;

            // Insert the new leaf node into the tree, which may cause the tree to rebalance if necessary.
            insertLeafNode(nodeIndex);

            VASSERT(_nodes[idx].IsLeaf(), "Added node should be a leaf.");

            // Return the index of the newly inserted node.
            return nodeIndex;
        }

        /** @brief Adds an object to the tree. Its AABB is inflated by the tree's inflation percentage.
         * @param aabb The AABB of the object.
         * @param dataPtr The pointer to store with the object. GetNodeDataPointer() returns it. What it points to must
         * live until the object is removed from the tree.
         * @returns The index of the object's leaf, which identifies the object in all other calls. */
        VE_INLINE u32 AddObject(const AABB &aabb, void *dataPtr) {
            // Take a node from the free list.
            const u32 nodeIndex = allocateNode();
            const auto idx = static_cast<size_t>(nodeIndex);

            // Inflate the AABB, so that the object can move a little before the tree has to be updated.
            const glm::vec3 inflation(aabb.GetExtents() * _inflationPercentage);
            _nodes[idx].AABB.SetMinMax(aabb.GetMin() - inflation, aabb.GetMax() + inflation);

            // Set the height of the new leaf node to 0.
            _nodes[idx].Height = 0;

            // Store the user-defined data pointer in the node.
            _nodes[idx].DataPtr = dataPtr;

            // Insert the new leaf node into the tree, which may cause the tree to rebalance if necessary.
            insertLeafNode(nodeIndex);

            VASSERT(_nodes[idx].IsLeaf(), "Added node should be a leaf.");

            // Return the index of the newly inserted node.
            return nodeIndex;
        }

        /** @brief Tells the tree that an object has moved or changed its size. Nothing happens while the new AABB is
         * still inside the object's fat AABB. Otherwise, the leaf is removed and inserted again with a new fat AABB.
         * @param nodeIndex The index of the object's leaf.
         * @param newAABB The new AABB of the object.
         * @param forceReinsert True to insert the leaf again even if the new AABB is still inside the fat one.
         * @returns True if the leaf was inserted again, so the object may overlap other objects now. False if the tree
         * didn't change. */
        bool UpdateObject(u32 nodeIndex, const AABB &newAABB, bool forceReinsert);

        /** @brief Removes an object from the tree. Its node returns to the free list, so its index may be given to an
         * object that is added later. The tree doesn't free the data that the caller stored with the object.
         * @param nodeIndex The index of the object's leaf. */
        VE_INLINE void RemoveObject(u32 nodeIndex) {
            VASSERT(nodeIndex < _nodes.size(), "Invalid node index.");
            VASSERT(_nodes[static_cast<size_t>(nodeIndex)].IsLeaf(), "Can only remove leaf nodes.");

            // Remove the leaf node from the tree, which may cause the tree to rebalance if necessary.
            removeLeafNode(nodeIndex);

            // Release the node back to the free list so it can be reused for future insertions.
            releaseNode(nodeIndex);
        }

        /** @brief Returns the AABB of a node. For a leaf, this is the fat AABB, which is larger than the AABB of the
         * object.
         * @param nodeIndex The index of the node. It must be in use.
         * @returns The AABB that the tree stores for this node. */
        [[nodiscard]] VE_INLINE const AABB &GetFatAABB(u32 nodeIndex) const {
            VASSERT(nodeIndex < _nodes.size(), "Invalid node index.");

            return _nodes[static_cast<size_t>(nodeIndex)].AABB;
        }

        /** @brief Returns the AABB of the root, which encloses all objects in the tree. The tree must not be empty. */
        [[nodiscard]] VE_INLINE const AABB &GetRootNodeAABB() const {
            VASSERT(_rootNodeIndex != AABB_TREE_NULL_NODE, "Tree is empty.");

            return _nodes[static_cast<size_t>(_rootNodeIndex)].AABB;
        }

        /** @brief Returns the data associated with the leaf node.
         * @param nodeIndex The index of the leaf node to retrieve the data from. Must be a valid index into the _nodes vector and must correspond
         * to a leaf node.
         * @returns The data associated with the leaf node. */
        [[nodiscard]] VE_INLINE size_t GetNodeData(u32 nodeIndex) const {
            VASSERT(nodeIndex < _nodes.size(), "Invalid node index.");
            const auto idx = static_cast<size_t>(nodeIndex);
            VASSERT(_nodes[idx].IsLeaf(), "Can only get data from leaf nodes.");

            return _nodes[idx].Data;
        }

        /** @brief Returns a pointer to the data associated with the leaf node. The caller is responsible for ensuring that the pointer is used
         * safely and that the data it points to remains valid for the duration of its use.
         * @param nodeIndex The index of the leaf node to retrieve the data pointer from. Must be a valid index into the _nodes vector and must
         * correspond to a leaf node.
         * @returns A pointer to the data associated with the leaf node. */
        [[nodiscard]] VE_INLINE void *GetNodeDataPointer(u32 nodeIndex) const {
            VASSERT(nodeIndex < _nodes.size(), "Invalid node index.");
            const auto idx = static_cast<size_t>(nodeIndex);
            VASSERT(_nodes[idx].IsLeaf(), "Can only get data from leaf nodes.");

            return _nodes[idx].DataPtr;
        }

        /** @brief Finds all objects whose fat AABBs overlap an AABB.
         * @param queryAABB The AABB to test the objects against.
         * @param outResults Receives the indices of the overlapping leaves. They are added to what the vector already
         * holds, so clear it first if it shouldn't keep that. */
        void QueryOverlaps(const AABB &queryAABB, std::vector<u32> &outResults);

        /** @brief Finds every pair of overlapping objects in which at least one object is in the given list. The
         * smaller index always comes first in a pair. A pair appears twice if both of its objects are in the list.
         * @param nodeIndices The indices of the leaves to test against the whole tree.
         * @param outOverlappingPairs Receives the pairs of leaf indices. They are added to what the vector already
         * holds, so clear it first if it shouldn't keep that. */
        void QueryOverlappingPairs(const std::vector<u32> &nodeIndices, std::vector<Pair<u32, u32>> &outOverlappingPairs);

    private:
        /** @brief All nodes of the tree and all free nodes. Nodes refer to each other by their index in this vector,
         * because its memory moves when it grows. */
        std::vector<AABBTreeNode> _nodes;

        // WARN: The queries share this vector, so two threads must not query the same tree at the same time. Queries
        // from several threads would need one vector per thread.
        std::vector<u32> _queryNodesToVisit;

        /** @brief The index of the root, or AABB_TREE_NULL_NODE if the tree is empty. */
        u32 _rootNodeIndex;

        /** @brief The index of the first node in the list of free nodes, or AABB_TREE_NULL_NODE if there is none.
         * Adding an object takes nodes from this list, and removing one gives them back, so the vector rarely has to
         * grow. */
        u32 _firstFreeNodeIndex;

        /** @brief How much larger the fat AABB of a leaf is than the AABB of its object. With 0.1, every side moves
         * outward by 10% of the box's length along that axis. */
        f32 _inflationPercentage;

        /** @brief Takes a leaf out of the tree and balances the nodes above it. The leaf keeps its node, so that it can
         * be inserted again. Its parent goes back to the free list.
         * @param leafNodeIndex The index of the leaf. */
        void removeLeafNode(u32 leafNodeIndex);

        /** @brief Puts a leaf into the tree, at the place where the volumes of the AABBs above it grow the least, and
         * balances the nodes above it.
         * @param leafNodeIndex The index of the leaf. Its AABB and height must be set. */
        void insertLeafNode(u32 leafNodeIndex);

        /** @brief Gives a node back to the free list.
         * @param nodeIndex The index of the node. It must not be part of the tree anymore. */
        void releaseNode(u32 nodeIndex);

        /** @brief Rotates a subtree if one of its two sides is more than one level higher than the other one.
         * @param nodeIndex The index of the subtree's root.
         * @returns The index of the subtree's root after the balancing. A rotation changes it. */
        u32 balanceSubtree(u32 nodeIndex);

        /** @brief Takes a node from the free list. If the list is empty, the vector grows first. References to nodes
         * are invalid after that.
         * @returns The index of the new node. The caller sets its data. */
        u32 allocateNode();
    };

} // namespace Vulkyrie
