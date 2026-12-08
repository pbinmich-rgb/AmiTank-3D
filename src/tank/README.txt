TANK - small Battlezone-style prototype
======================================

Build from the project root on the Amiga:
    smake tank tank_test
    tank_test
    tank

SAS/C 6.x, root SCOPTIONS, 68000. PAL A500, 512 KB Chip RAM plus up to
512 KB Fast RAM. Compile and run manually in Amiga Forever.

Controls
--------
Cursor up/down: accelerate forward/reverse; the opposite direction brakes first. Cursor left/right: turn hull and gun.
Space: fire; hold for repeated shots.
Tab: switch filled checkerboard / line grid (checkerboard is the default).
Escape or left mouse button: exit (release held controls to finish exiting).
After defeat, release Space and press it again to restart.

Make sure Amiga Forever sends the cursor keys and Space to the Amiga
keyboard, rather than capturing those keys for joystick emulation.

Input polls CIA-A's serial receive flag during the existing interrupt-
disabled display takeover, decodes key-down/key-up events, and performs
the keyboard handshake. It retains simultaneous held controls and restores
the original serial control register before the display host resumes the OS.
No keyboard interrupt handler or CIA timer is installed.

Player health: three marks at top left. Enemy health: top right.
A border flashes on a hit; a large X means defeat.
Both tanks take three hits. Each player kill counts toward a three-kill level.
The level indicator is centred at the top. Levels 1--3 have one opposing
tank; levels 4--7 have two. A new level starts when the third kill is made.
At level 7 the game remains at the final difficulty.

Three solid 80-unit cubes are centred at (-160,260), (180,380), (-280,-180).
They block both tanks and shells. Shell collision tests the whole travelled
segment, so shots cannot step through a thin corner. The initial firing
lane is clear. Enemy respawns choose a position clear of cubes and inside the arena.

Enemy response is level-controlled. Target updates / turn intervals in ticks:

    level:       1   2   3   4   5   6   7
    target:     50  42  34  28  23  19  16
    turn:        6   5   5   4   4   3   3

At 50 simulation ticks/s, level 1 has a one-second target delay. Shell speed rises by level: 5, 6, 7, 8, 9, 10 and 11 world units per frame. Both tanks accelerate to a capped speed and coast down when no drive key/path is held. It shoots
along its current barrel direction toward the remembered position. Hull and
turret still rotate together. Each active tank respawns after 100 frames. A destroyed enemy becomes an 18-frame white radial burst before it respawns; this uses eight short blitter lines each frame and no extra Chip buffer.

When a cube blocks the remembered route, a small 14-node visibility graph
chooses a waypoint around cube corners. This is rebuilt only on target
updates while blocked, not every rendered frame. Tanks stop on collision;
the enemy turns toward the waypoint before advancing.

Graphics and performance
------------------------
The display uses three bitplanes (eight colours). The floor writes PLANE 0
ONLY. Both modes use a world-aligned 128-unit grid
with at most 34 candidate boundaries. The far horizon above row 118 is blank.

The default checkerboard uses XOR one-dot boundary lines, a right-edge seed
for each raster row, and ONE inclusive fill blit over rows 118..255.
There is no per-tile polygon fill, scratch-mask copy or CPU pixel/span fill.
The fill physically scans right-to-left and bottom-to-top, with carry reset
for each row. The solid tank is rendered after the floor fill.

Filled boundaries use continuous screen-edge intersections rounded inward
to integer raster rows. Both endpoint rows are included; a boundary visible
on only one row becomes a point. Horizontal world lines are omitted from
the boundary pass: they change row colour through the seed calculation.
XOR cancels coincident crossings. Column 319 is reserved for the seed,
so boundary dots stop at column 318. The last column and inclusive edges
follow this raster convention rather than exact per-pixel inverse mapping.

Right-edge phase uses two initial variable-denominator divisions followed
by quotient/remainder updates for 138 rows. Only 138 boundary bits are written
by the CPU, after waiting for line DMA. This replaces the old whole-floor
CPU span loop. Seed storage adds 138 bytes to the CPU workspace, no Chip RAM.

Tab selects the cheaper normal line-grid mode for direct comparison.
The checkerboard adds stricter boundary clipping, seed preparation and one
20-word x 138-row fill pass. It should cost less than the old CPU checkerboard
or per-tile polygons, but more than the line grid. Actual frame speed still
needs measurement on the emulated stock A500.

Palette indices are: 0 black; 1 brown floor; 2/3 blue cube shades; 4/5/6
green tank shades; 7 white. The ground, cubes and tanks therefore have
distinct colours without additional draw passes.

The tank has 24 vertices and 18 quad faces across hull, turret and gun.
Backfaces are rejected; remaining faces use the existing mean-depth painter
sort and blitter mask/fill path. Faces write all three planes with pens 4/5/6,
covering the floor underneath. The floor never writes plane 1.
The tank uses dark, medium and bright green (RGB4: 064, 0A3, 7F8).
The hull is dark/medium, the turret bright, and the gun dark/medium.
The floor shares dark green; the sky begins deep blue and the floor darkens to red. The Copper changes colours 0 and 1 in 24 raster bands: eleven blue sky steps compress toward the horizon, then thirteen red/brown floor steps lead down to the lower screen. The Copper list is 368 bytes, 288 bytes above the non-gradient host. The palette
is patched once at startup with no additional Chip RAM or rendering passes.

Solid faces cost more than wireframe edges: 48 projection divisions for
24 vertices, plus face checks/sorting and mask clear/edge/fill/application
blits. Nearby large faces cost more blitter time. The floor removes the
old per-row span divisions and bulk CPU bitmap writes. Expected net improvement
needs emulator measurement; no stock A500 frame rate is claimed.

Three cubes add at most 24 transformed vertices and 18 candidate faces. A
second enemy adds up to 24 more vertices and 18 candidate faces at levels 4--7.
Objects wholly outside conservative view bounds or farther than about 1100
units are rejected early. Visible cube and tank faces share one global
far-to-near order (54-face capacity), reusing the existing frame workspace.
This adds about 1.6 KiB of CPU face storage, no Chip buffers. Cube faces
near the camera add the most blitter work. Collision uses comparisons and
cross products; route planning is an occasional CPU cost during detours.

Each physical buffer tracks the previous scene's upper extent on plane 0,
and the previous foreground extent on plane 1, for clearing. Grid preparation
is CPU-only; drawing uses blitter lines and, in checkerboard mode, one fill. The existing polygon mask is
reused. Three double-buffered display planes plus the mask occupy about
70 KiB of Chip RAM; CPU game/render workspace prefers Fast RAM.

Polygon screen-edge and near-plane rejection remain: an affected face can
disappear instead of being clipped. The floor has its own inexpensive line
intersection calculation so grid lines reach the screen boundary.
The simple face painter is not a general solution for intersecting models.
Shells and the HUD are overlays; shells do not have depth occlusion.

Simulation still advances once per rendered frame. Missed refreshes slow
movement and cooldowns. No frame-loop allocations, floating point, audio,
textures or graphics.library drawing calls.

Validation
----------
tank_test is CPU-only: gameplay, grid/fill bounds, right-edge seed guards,
seed values and translation parity,
simultaneous key-down/key-up decoding, solid-model preparation/sorting,
cube collisions, shell blocking, delayed aiming and an enemy detour.
It links the renderer and key module but never calls their hardware paths.
Host arithmetic checks do not substitute for SAS/C or the real keyboard/
blitter test in the emulator.

Failure codes:
10..18 gameplay (reset, forward, camera, turn, kills, respawn, defeat,
restart, boundary respectively).
20 reference grid axes; 21 grid count; 22 translated count;
23 grid screen bounds; 24 translated endpoints; 25 seed guards/reference;
26 translated checker parity; 27 fill boundary count; 28 fill boundary bounds.
30..34 key combinations, releases and lost-sync handling; 35/36 Tab down/up.
40 model preparation; 41 visible faces; 42 face order.
50 cube occupancy; 51 swept segment; 52 player collision; 53 shell collision;
54/55 remembered aim; 56/57 turn cadence; 58/59 enemy detour;
60 level advance; 61 second-enemy wave.

Files
-----
tank_game.c/h: cube layout/collision, level waves, delayed AI, routing, shots, camera.
tank_floor.c/h: line-grid/fill-boundary preparation and right-edge seeds.
tank_keys.c/h: held-key decoding and direct keyboard polling.
tank_sound.c/h: direct Paula fire/impact sounds using two DMA channels.
tank_model.c/h: solid hull, turret, gun and cube meshes.
tank_main.c: display, rendering and game loop.
tank_test.c: CPU regression tests.


