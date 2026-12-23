// The algorithms for pairs with a convex polyhedron. They share the internal GJK and SAT code, so they are one module.
export module vulkyrie.physics.collision.narrowphase.convex_polyhedron_algorithms;

export import :capsule_vs_convex_polyhedron_algorithm;
export import :convex_polyhedron_vs_convex_polyhedron_algorithm;
export import :sphere_vs_convex_polyhedron_algorithm;

// Private: nothing in these is exported.
export import :internal.gjk.gjk_algorithm;
export import :internal.gjk.voronoi_simplex;
export import :internal.sat.sat_algorithm;
