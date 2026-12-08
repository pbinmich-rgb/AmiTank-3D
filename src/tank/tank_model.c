#include "tank_model.h"

/* Hull, raised turret and rectangular gun. Faces use outward winding. */
static const Vec3D vertices[] = {
    {-25,0,-32},{25,0,-32},{25,0,32},{-25,0,32},
    {-25,14,-32},{25,14,-32},{25,14,32},{-25,14,32},
    {-13,14,-14},{13,14,-14},{13,14,16},{-13,14,16},
    {-10,27,-11},{10,27,-11},{10,27,13},{-10,27,13},
    {-2,20,13},{2,20,13},{2,20,49},{-2,20,49},
    {-2,24,13},{2,24,13},{2,24,49},{-2,24,49}
};
static const Face3D faces[] = {
    /* Direct three-plane materials: blue hull, light-green hull roof,
     * red turret and green gun.  Adjacent sides use paired shades. */
    {4,2,{0,1,2,3}},{4,7,{4,7,6,5}},
    /* z-facing and x-facing sides use separate pens.  A visible cuboid
     * always contains one surface from each axis, giving real contrast. */
    {4,2,{0,4,5,1}},{4,2,{3,2,6,7}},
    {4,3,{0,3,7,4}},{4,3,{1,5,6,2}},
    {4,4,{8,9,10,11}},{4,5,{12,15,14,13}},
    {4,4,{8,12,13,9}},{4,4,{11,10,14,15}},
    {4,5,{8,11,15,12}},{4,5,{9,13,14,10}},
    {4,6,{16,17,18,19}},{4,7,{20,23,22,21}},
    {4,6,{16,20,21,17}},{4,6,{19,18,22,23}},
    {4,7,{16,19,23,20}},{4,7,{17,21,22,18}}
};
static const Edge3D tank_edges[] = {
    {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
    {0,4},{1,5},{2,6},{3,7},
    {8,9},{9,10},{10,11},{11,8},{12,13},{13,14},{14,15},{15,12},
    {8,12},{9,13},{10,14},{11,15},
    {16,17},{17,18},{18,19},{19,16},{20,21},{21,22},{22,23},{23,20},
    {16,20},{17,21},{18,22},{19,23}
};
const Mesh3D TankMesh = {vertices,24,tank_edges,36,faces,18};

/* At distance the turret and gun are below a pixel or two.  Keeping only
 * the hull saves sixteen vertex transforms and twelve face submissions. */
static const Vec3D far_vertices[] = {
    {-25,0,-32},{25,0,-32},{25,0,32},{-25,0,32},
    {-25,14,-32},{25,14,-32},{25,14,32},{-25,14,32}
};
static const Face3D far_faces[] = {
    {4,2,{0,1,2,3}},{4,7,{4,7,6,5}},
    {4,2,{0,4,5,1}},{4,2,{3,2,6,7}},
    {4,3,{0,3,7,4}},{4,3,{1,5,6,2}}
};
static const Edge3D far_edges[] = {
    {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
    {0,4},{1,5},{2,6},{3,7}
};
const Mesh3D TankFarMesh = {far_vertices,8,far_edges,12,far_faces,6};

/* The alternate tank is a horizontal four-sided pyramid: the upper rear
 * pair is advanced toward the nose, forming a strong wedge silhouette.
 * A narrow horizontal three-sided pyramid rises from the top as turret/gun.
 * Nine faces replace the classic tank's eighteen. */
static const Vec3D future_vertices[] = {
    {-25,0,-32},{25,0,-32},{15,24,-12},{-15,24,-12},{0,9,44},
    {-4,20,6},{4,20,6},{0,26,6},{0,23,36}
};
static const Face3D future_faces[] = {
    /* Blue wedge hull, with its upward sloping face in bright green. */
    {4,2,{0,3,2,1}},
    {3,2,{0,4,3}},{3,7,{3,4,2}},{3,3,{2,4,1}},{3,2,{1,4,0}},
    /* Thin three-sided horizontal turret: triangular rear and long point. */
    {3,4,{5,7,6}},
    {3,4,{5,6,8}},{3,5,{6,7,8}},{3,4,{7,5,8}}
};
static const Edge3D future_edges[] = {
    {0,1},{1,2},{2,3},{3,0},{0,4},{1,4},{2,4},{3,4},
    {5,6},{6,7},{7,5},{5,8},{6,8},{7,8}
};
const Mesh3D TankFutureMesh = {
    future_vertices,9,future_edges,14,future_faces,9
};

/* The far model retains only the five-face pyramid hull. */
static const Vec3D future_far_vertices[] = {
    {-25,0,-32},{25,0,-32},{15,24,-12},{-15,24,-12},{0,9,44}
};
static const Face3D future_far_faces[] = {
    {4,2,{0,3,2,1}},
    {3,2,{0,4,3}},{3,7,{3,4,2}},{3,3,{2,4,1}},{3,2,{1,4,0}}
};
static const Edge3D future_far_edges[] = {
    {0,1},{1,2},{2,3},{3,0},{0,4},{1,4},{2,4},{3,4}
};
const Mesh3D TankFutureFarMesh = {
    future_far_vertices,5,future_far_edges,8,future_far_faces,5
};

/* One thin, two-sided wall.  A single quad keeps cover inexpensive on an
 * A500 while still providing a useful sightline and collision barrier. */
static const Vec3D wall_vertices[] = {
    {-40,0,0},{40,0,0},
    /* Shells fly at y=22. A 40-unit wall clearly blocks them even
       in perspective, while remaining a single inexpensive quad. */
    {-40,40,0},{40,40,0}
};
static const Face3D wall_faces[] = {
    /* Solid walls are green. Damage stages replace this with red. */
    {4,6,{0,1,3,2}}
};
static const Edge3D wall_edges[] = {
    {0,1},{1,3},{3,2},{2,0}
};
const Mesh3D TankWallMesh = {wall_vertices,4,wall_edges,4,wall_faces,1};

/* A shell is deliberately small: a six-sided cube centred at its flight height. */
static const Vec3D shell_vertices[] = {
    {-3,-3,-3},{3,-3,-3},{3,-3,3},{-3,-3,3},
    {-3,3,-3},{3,3,-3},{3,3,3},{-3,3,3}
};
static const Face3D shell_faces[] = {
    {4,4,{0,1,2,3}},{4,5,{4,7,6,5}},
    {4,4,{0,4,5,1}},{4,4,{3,2,6,7}},
    {4,5,{0,3,7,4}},{4,5,{1,5,6,2}}
};
static const Edge3D shell_edges[] = {
    {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
    {0,4},{1,5},{2,6},{3,7}
};
const Mesh3D TankShellMesh = {shell_vertices,8,shell_edges,12,shell_faces,6};

/* Tall jammer pylon: four inexpensive sloping faces establish the tower,
 * while the deliberately over-wide top bar remains readable at distance as
 * the source of radar interference. */
static const Vec3D jammer_vertices[] = {
    {-12,0,-12},{12,0,-12},{12,0,12},{-12,0,12},{0,48,0},
    {-26,41,0},{26,41,0},{26,47,0},{-26,47,0}
};
static const Face3D jammer_faces[] = {
    {3,4,{0,1,4}},{3,5,{1,2,4}},{3,4,{2,3,4}},{3,5,{3,0,4}},
    {4,7,{5,6,7,8}}
};
static const Edge3D jammer_edges[] = {
    {0,1},{1,2},{2,3},{3,0},{0,4},{1,4},{2,4},{3,4},
    {5,6},{6,7},{7,8},{8,5}
};
const Mesh3D TankJammerMesh = {
    jammer_vertices,9,jammer_edges,12,jammer_faces,5
};

/* Relay and command-core marker: a compact bright obelisk.  Its small face
 * count lets several static objectives remain visible without becoming a
 * close-range polygon problem on the A500. */
static const Vec3D relay_vertices[] = {
    {-10,0,-10},{10,0,-10},{10,0,10},{-10,0,10},{0,38,0}
};
static const Face3D relay_faces[] = {
    {3,2,{0,1,4}},{3,3,{1,2,4}},{3,7,{2,3,4}},{3,3,{3,0,4}}
};
static const Edge3D relay_edges[] = {
    {0,1},{1,2},{2,3},{3,0},{0,4},{1,4},{2,4},{3,4}
};
const Mesh3D TankRelayMesh = {
    relay_vertices,5,relay_edges,8,relay_faces,4
};



