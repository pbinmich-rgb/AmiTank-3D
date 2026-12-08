QUICK START

Copy the files to an Amiga disk:
tank
sounds/(all)
tank_dashboard.iff
tank_score.dat

Run "tank".


Target: Amiga 500, 68000, OCS, 512 KB Chip RAM plus up to 512 KB Fast RAM.
Compiler: SAS/C 6.x. Graphics: direct custom-chip registers, no FPU or ECS.
Windows project root: E:\amigadev
Build and run manually inside Amiga Forever using your Amiga-side mapping
of that directory. C source uses C89-style declarations and Amiga types.

Files
-----
include/hw.h                 Custom registers and pointer helper.
include/blitter.h            Public blitter and polygon API.
src/blitter.c                Clear, lines, row-range fills and polygon fill.
include/video.h, src/video.c PAL 320x256, 3-plane demo host and Chip RAM mask.
src/demo.c                   Visual test, left-mouse press/release to exit.
tests/blitter_test.c         Separate automated test executable for the Amiga.
smakefile                   SAS/C incremental build for both executables.
smakefile.test              Test-only entry point using the shared rules.
SCOPTIONS                  Shared 68000 compiler settings and include paths.
include/math3d.h, src/math3d.c     Q14 rotations, translation and projection.
include/render3d.h, src/render3d.c Mesh preparation, wireframe, painter faces.
src/demo3d.c                      Double-buffered rotating-cube demonstration.
tests/math3d_test.c               CPU-only math and face-list regression tests.

Build the demonstrations and tests
----------------------------------
In an Amiga Shell, CD to the Amiga-side mapping of E:\amigadev, with the
normal SAS/C 6.x installation active (SC in the command path, INCLUDE:
pointing to compiler/Amiga headers, and the normal linker libraries).
Then use:

    smake                         Build all four executables.
    smake demo                    Build only the visual demo.
    smake demo3d                  Build the rotating 3D demonstration.
    smake blitter_test            Build only the hardware tests.
    smake math3d_test             Build only the CPU math/face-list tests.
    smake -f smakefile.test        Build both test executables.
    smake check                   Build/run CPU tests, then hardware tests.
    smake clean                   Remove the named objects/executables.

The descriptions above are not part of the commands. Run demo, demo3d,
math3d_test or blitter_test by name from this directory after building. All objects
and executables are placed in the project root; no output drawers need
to be created. Shared objects are reused across executable targets.
Each executable links only its own main function. Header, smakefile and
SCOPTIONS changes trigger the relevant rebuilds. No GNU make is required.

SCOPTIONS selects 68000 code, disables generated icons and compiler stack
checks, and adds include/ followed by the existing INCLUDE: assign. Stack
checks are disabled because rendering runs during OS takeover. The SC
driver supplies the normal SAS/C startup and libraries when linking.
No separate graphics.library drawing library is required. Add optimization
or debugging options to SCOPTIONS if needed; it is a build dependency.
Keep these builds in the project root so SC reads the intended SCOPTIONS.

The test program restores the display before printing "Blitter tests
passed." or a numerical failure code. The smakefiles have been checked for
paths, dependencies and separate entry points here; actual SAS/C compilation
and execution remain manual in Amiga Forever.

Integer 3D demonstration
-----------------------
Build with smake demo3d, then run demo3d. Two copies of the same cube rotate
and translate: wireframe at left, backface-culled filled faces at right.
Press/release the left mouse button to exit. The previous static 2D demo
and its blitter tests remain separate targets.

The 3D loop has no allocation or floating-point work:
  M3DRotation -> M3DTransform -> M3DProject -> visible face list -> blitter.
Coordinates are WORD integers. A 65-WORD quarter-sine table supplies Q14
coefficients, using 256 angle units per full turn. Rotations apply X, Y,
then Z. LONG intermediates hold products; rounding is symmetric about zero.
World x points right, y up, and z away from the camera. Projection flips y
for the screen and divides by positive camera z. Current projection uses
integer division; reciprocal tables can follow after measurement.

Object coordinates are limited to +/-1023 per component and translation
to +/-8191. Viewports may be up to 1024x1024 with focal length 1..1024.
M3DProject rejects points closer than near_z or outside the viewport.
The renderer omits an edge or face if ANY of its vertices is rejected.
It does not clip crossing primitives; these may disappear at the boundary.
All 256 demo poses stay inside the screen and the cleared object region.

Mesh3D uses explicit vertex, edge and face arrays. Limits per prepared mesh:
32 vertices, 64 edges, 32 faces, up to eight vertices in each planar face.
Frame3D is a caller-owned CPU workspace, reusable between objects/frames.
R3DPrepare validates indices, transforms vertices and builds a face list.
Faces use outward winding; visible faces project clockwise on the y-down
screen. The default path rejects backfaces and insertion-sorts the remaining
faces by mean camera-space z, farthest first. R3DWireframe draws indexed
edges; R3DSolid sends the prepared faces to BlitPolygonFill.

For your constrained-orientation models, pass a precomputed array of face
indices and its count to R3DPrepare instead of NULL,0. That list is assumed
already culled and ordered and bypasses runtime backface tests and sorting.
Projection validity is still checked. Mean-depth painter ordering cannot
resolve intersecting polygons, cyclic overlap or order separate objects.

Double buffering and memory
---------------------------
VideoOpen keeps the original single-buffer behavior. VideoOpenBuffered
allocates two display buffers; planes[] always names the writable back
buffer. VideoSwapBuffers waits for the blitter and PAL beam row 300, patches
the Copper pointers for the next frame, then exposes the old display buffer
for drawing. The old wait at beam row 256 was inside the visible picture.
The 320x256 PAL display starts on beam row 44 and ends before row 300.

3D demo graphics payload in Chip RAM:
  Six display planes: 6 * 10,240 = 61,440 bytes.
  Reusable fill mask:               10,240 bytes.
  Copper allocation:                    80 bytes.
  Total:                           71,760 bytes (about 70 KB).
This excludes allocator overhead, executable, stack and operating-system
memory. No full-size saved background or extra polygon masks are allocated.
Frame3D is roughly 0.6 KB; demo3d requests Fast RAM for it, with a public-RAM
fallback. Code, lookup tables and model arrays are ordinary CPU data; only
hardware-visible buffers are forced to Chip RAM. No expansion is required
by the algorithms, and the design budget allows at most 512 KB Fast RAM.

The floor background is drawn once on plane 0 of each physical buffer.
On reuse, only rows 40..215 of the two planes are cleared for the moving
cubes. The floor and the unused bits in its other plane remain untouched.
The fixed dirty region is specific to this demonstration, not a general
dirty-rectangle tracker. Frame rate has not yet been measured on the A500.

3D validation
-------------
Host checks of translated source arithmetic passed 772 rotation cases
against independent floating-point rotations (within one coordinate unit),
and 512 projected demo views. Projected demo vertices stay within x=35..285,
y=84..172; each solid cube has one to three visible faces in sorted order.
Additional checks cover precomputed ordering, invalid meshes, near-plane
and viewport rejection, output preservation and in-place transforms.
These are not a C compilation or cycle-accurate hardware test.

math3d_test exercises the actual C math and preparation code on the Amiga
without display takeover. Codes 101..107 identify trig/transform failures,
201..205 projection failures and 301..306 face-list failures. Blitter code
is linked to satisfy renderer symbols but is never called by this test.
Compile/run this, blitter_test and demo3d manually in Amiga Forever; buffer
swap timing and rendered pixels still require that target validation.

Demo appearance
---------------
The first rendering pass draws four one-dot boundaries directly into plane
0, then fills rows 224..255 once to make two red background wedges. It uses
the initially blank allocations from VideoOpen, with no per-plane clears,
scratch mask or copy across the other planes. The line fan follows.
A white triangle covers its middle, a green
diamond covers the triangle, and a smaller black diamond erases the center.
A red concave L sits at the lower left. Red/white outlines and the two
original top rectangles remain as primitive checks. This is a static,
single-buffer demo; double buffering is a later step.

Direct background rendering on selected planes
---------------------------------------------
Use BlitFillLine to accumulate arbitrary boundaries in a single bitplane.
It sets ONEDOT, XORs the crossings, and normalizes nonhorizontal edges to
run downwards. No polygon is constructed or closed automatically.

    /* Plane 0 is blank; all other planes remain untouched. */
    BlitFillLine(planes[0], 40, 60, 128, 20, 255, BLIT_FILL_KEEP_TOP);
    BlitFillLine(planes[0], 40, 260, 128, 300, 255, BLIT_FILL_KEEP_TOP);
    BlitFillRows(planes[0], 40, 256, 128, 256 - 128);
    BlitWait();

This fills between the two boundaries from row 128 through row 255,
inclusive, directly into plane 0. Repeat for plane 1 only if the background
needs it. There is no implicit plane loop, clear, scratch allocation, or
mask-to-pen copy. Multiple pairs of boundaries create multiple filled spans.
XOR means drawing an identical boundary twice cancels it; this is parity
fill, not an automatic union of overlapping polygons.

BlitFillLine's final argument controls endpoint coverage:
  BLIT_FILL_KEEP_TOP: one dot on every row from top through bottom. This
    is asynchronous. A horizontal line or single point emits its first dot.
  BLIT_FILL_SKIP_TOP: omit the top row, include the bottom row. Horizontal
    lines do nothing. This waits for a CPU endpoint correction and is the
    policy used by BlitPolygonMask for joined edges/shared vertices.
The first visited pixel on a shallow edge's last row may precede its exact
endpoint in x. This is the blitter's ONEDOT coverage, not full line coverage.
For a downward chain, keep the first segment's top and skip subsequent
segments' tops so the shared row contributes only once.

BlitFillRows arguments are plane, stride, bitmap height, starting row, and
row count. The starting row is inclusive; start + count is exclusive. It
fills the full width and preserves all rows outside that range. Invalid
ranges return FALSE without starting a blit; a valid range returns TRUE
after starting an asynchronous fill. The next blitter call waits as needed.

"Starting row" describes the region, not the hardware traversal order:
Amiga area fill requires descending mode, so this single blit runs from
the bottom-right of the range toward its top-left. The fill carry resets
to zero on every row; there is no vertical propagation. An odd number of
crossings deliberately fills out to the left edge. This is not a
beam-following, physically top-to-bottom rendering routine.

Draw all boundaries before filling a plane. The selected region must
contain only the intended crossings, not pixels from an earlier frame.
On buffer reuse, reset dirty regions as needed; deeper planes need no clear
if they are still zero. The one-shot demo starts with MEMF_CLEAR buffers.

Polygon API
-----------
The usual entry point is:

    BlitPolygonFill(planes, depth, bytes_per_row, bitmap_height,
                     scratch_mask, xy, vertex_count, pen);

xy contains WORD x,y pairs. Vertices must already be clipped inside the
bitmap. The function validates input before drawing, returns BOOL, and
waits for the final blit. Pen zero is an opaque erase, not transparency.
The mask and destination planes must be separate even-aligned Chip RAM
allocations of at least bytes_per_row * bitmap_height bytes each.

The lower-level stages are available separately:

1. BlitPolygonMask: clear word-aligned bounds and XOR one-dot edges.
2. BlitAreaFill: descending inclusive fill of the mask, in place.
3. BlitMaskPen: copy a constant pen through the mask into every plane.

BlitWordRect describes horizontal bounds in 16-pixel words and vertical
bounds in raster rows. Only this rectangle of scratch memory is cleared
or filled. Scratch content elsewhere is unspecified and must not be used
as part of this polygon's mask. BlitAreaFill is asynchronous; the other
two stages wait. Call BlitWait before reading, freeing, or reusing memory
touched by an asynchronous primitive.

Raster rules and limits
-----------------------
- Same stride for mask and all destination planes: 2..128 even bytes.
- Bitmap height: 1..1024 rows; depth: 1..8; 3..1024 polygon vertices.
- The renderer does not allocate memory or clip geometry.
- Blitter DMA must be enabled and the caller must have exclusive ownership.
- Horizontal/zero-length edges generate no fill crossings.
- Polygons with zero signed area produce an empty mask.
- Edges always run from top to bottom and cover (top, bottom].
- ONEDOT generates the first visited pixel on each row. After waiting,
  one CPU byte XOR removes the top dot. Coincident crossings XOR away.
- Either winding gives the same mask. Simple concave polygons work using
  even/odd crossings; this is not a general tessellator.
- Inclusive fill keeps the remaining crossing pixels. Very narrow tips
  and coincident edges may disappear. This integer coverage convention is
  not a subpixel/top-left rule; outlines are a separate operation.
- A 64-word BLTSIZE width is encoded as zero; zero-size calls are rejected.

Demo host
---------
VideoOpen allocates two 10,240-byte display planes plus one 10,240-byte
scratch mask in Chip RAM. Partial allocation failures free all resources.
The host uses Exec for memory/startup/shutdown and opens graphics.library
only to inspect the system Copper list for restoration. Rendering uses
the custom registers directly. The Copper structure header is included
explicitly. Takeover waits for an active blit and disables sprite DMA;
interrupt enables are captured before Disable().

Validation
----------
Host-side logic checks passed for 4,225 line-direction endpoint cases
using the octant function extracted from the source. An ONEDOT geometry
model passed even-crossing/winding checks for 15,625 small triangles.
The mask-to-pen minterm passed all eight Boolean input combinations.
These checks are not a SAS/C compilation or hardware/emulator execution.
The direct row-fill addition also passed 1,536 range/register cases and
8,018,400 simulated word-address bounds checks, plus ten invalid-input
cases with no register writes. These used translated source arithmetic;
they do not substitute for the target tests below.

The target-side blitter_test exercises the actual hardware routines:
  100..152: all octants, axes, a point, endpoints, pixel counts, XOR erase.
  200..213: all four pens over patterned backgrounds, mask padding.
  300..340: flat tops/bottoms, winding, parity, concavity, tiny/degenerate
            polygons, repeated vertices, and full-screen boundary vertices.
  400..403: 64-word plane fill, rectangle clear, area fill and mask copy.
  500..501: invalid coordinates/counts and scratch alias rejection.
  600..627: one-dot row counts in all octants, reversed endpoints, top policy.
  630..637: batched boundaries, starting/ending rows, untouched other planes
            and scratch, invalid ranges, final row and 1024-row fill limit.
Compilation and execution in Amiga Forever are pending manual validation.

Register references
-------------------
Commodore Amiga Hardware Reference Manual, chapter 6, especially figure
6-8 (screen-coordinate octant directions) and Area Fill Mode:
https://www.theflatnet.de/pub/cbm/amiga/AmigaDevDocs/hard_6.html
Amiga hardware/blit.h (DESC, FILL_OR and FILL_CARRYIN definitions):
https://d0.se/include/hardware/blit.h

Next steps
----------
After target validation: clipping, game-specific precomputed visibility
tables, scene-level object ordering, then measured performance improvements.
