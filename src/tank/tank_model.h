#ifndef TANK_MODEL_H
#define TANK_MODEL_H
#include "render3d.h"
/* Classic three-cuboid tank. */
extern const Mesh3D TankMesh;
extern const Mesh3D TankFarMesh;
/* Nine-face pyramid/wedge tank and its five-face distant hull. */
extern const Mesh3D TankFutureMesh;
extern const Mesh3D TankFutureFarMesh;
extern const Mesh3D TankWallMesh;
extern const Mesh3D TankShellMesh;
/* Static mission markers.  They are intentionally tiny low-face meshes and
 * are not added to the yaw cache's six high-use vehicle slots. */
extern const Mesh3D TankJammerMesh;
extern const Mesh3D TankRelayMesh;
#endif
