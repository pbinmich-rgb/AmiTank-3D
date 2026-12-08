# Building a 3D Tank Game for the Amiga 500

# Foreword: the machine I came back to

I bought my Amiga 500 at sixteen years old, in 1987. By then I had already
spent years writing Z80 and 6502 assembly on the Sinclair ZX Spectrum and BBC
Micro Model B. Those early machines taught me that the screen was not an
abstraction. It was memory, timing, and a set of limits that rewarded anyone
willing to understand them closely.

I was fortunate to have Pete Cooke as a mentor. He was already a legend of
Spectrum game development, and he taught me the discipline of building
graphics-library routines from scratch. That experience left me with a
lasting interest in the parts of a game that sit below the visible result:
pixel layout, inner loops, data representation, and the small decisions that
separate an ambitious idea from one that actually runs on the target machine.

## An opening acknowledgement

Pete Cooke's place here is personal background, not the central argument of
this book. He was a recognised master of 1980s UK Spectrum game development,
best known for work including *Tau Ceti*, *Academy*, and *Micronaut One*. What
made his mentorship unusually valuable was that technical care was visible in
both his games and his published explanations of how they were made.

The [1987 *CRASH* interview](https://crashonline.org.uk/42/cooke.htm) records
exactly the kind of practice that mattered to me: he rewrote major routines
between *Tau Ceti* and *Academy*; shaped object records so multiplication could
use cheap shifts; and replaced a full object scan every frame with a
field-of-view flagging pass, which he estimated made the relevant work about
60 percent faster. His March 1987 ZX Computing article, [“The Value of
Tables”](https://electronicsandbooks.com/edt/manual/Magazine/Z/ZX%20Computing%20UK/ZXComputing_Mar_1987%20c20111224%20%5B92%5D.pdf),
also explains using lookup tables to make repeated graphics-address work both
simpler and faster. [Planet Sinclair's programmer
profile](https://rk.nvg.ntnu.no/sinclair/industry/programmers/petecooke.htm)
provides useful historical context for his standing in the Spectrum era.

For a young programmer, that was a powerful example: good assembly work was
not heroic micro-optimisation in isolation. It was improving the algorithm,
the data layout, and the machine time available to the whole system. That
lesson belongs in the introduction because it helped start the journey. The
chapters that follow stand on their own account of this Amiga project.

My career moved through many generations of technology. I worked on 1990s
desktop and database applications, continued to develop graphics systems for
the practical needs of 2D vector editing in IT applications, and later built
a Java 3D rendering pipeline for multi-platform software. That led onward to
RTOS work, graphics display controllers, command pipelines, and the systems
that turn application intent into work performed by hardware.

Eventually I returned to the question I could not have answered at sixteen:
what game might I have made on the Amiga if I had then known what I know now?
This project is an attempt to answer it honestly. It does not pretend that
modern experience removes the A500's constraints. It gives those constraints
new context. The goal is to combine the curiosity of the original era with
what later work taught me about rendering pipelines, memory ownership,
parallel hardware, timing, and the value of measuring a system before trying
to improve it.

The answer is still being written in code. This book records that journey as
it happens.

# Prologue: making a new Amiga game after the era passed

This book is for the person who remembers the first time an Amiga game made a
wireframe horizon, a filled tank, or a Copper sky seem impossible on a home
computer. It is also for the programmer who wants to understand what happens
when a game is built for the original machine rather than merely styled after
it.

The project began with a direct question: how much of a Battlezone-like game
can be made to feel convincing on a stock Amiga 500 with 512 KB of Chip RAM?
The answer was never going to come from a single clever routine. It came from
many small design decisions: use the Blitter for the work it does best, let
the 68000 prepare the next stage while DMA is active, accept a flat yaw-only
world, keep the enemy at a meaningful distance, and make every byte of Chip
RAM justify itself.

The source code accompanies this manuscript. Readers can take three paths
through it:

- **Play first:** run `tank`, learn the controls, and see which game choices
  are visible results of the engineering.
- **Build along:** compile the milestone programs and tests with SAS/C, then
  make one subsystem at a time work on an emulator or an A500.
- **Study the pipeline:** read the before/after examples, diagrams, and source
  map while tracing a complete frame from input through page flip.

The book does not argue that every Amiga game should use this renderer. It
shows how one particular game became fast enough, stable enough, and distinct
enough by respecting the machine it runs on.

## A practical chronicle of the renderer, the game, and the constraints

This project began as a small Battlezone-inspired experiment and became a
serious exercise in making a 3D game feel alive on a stock Amiga 500. The
goal was never to recreate a commercial game feature for feature. It was to
build a game that feels good to play while respecting the machine: a 7.14 MHz
68000, custom chips with their own strengths and limits, 512 KB of Chip RAM,
and optional Fast RAM for code and working data.

The useful story is not simply that the game acquired tanks, a floor, sound,
and a dashboard. The important story is the path from a conventional C
renderer to a pipeline that gives the 68000 useful work while the Blitter is
busy. Each stage exposed a different limiting factor and changed the design
of the one after it.

# Part I — Establishing a safe baseline

## 1. Design contract

The game targets a real Amiga 500 first. Faster Amigas and emulators should
improve frame rate, but must not make the world run faster. Movement, turning,
reloads, projectiles, enemy decisions, and explosions are measured in elapsed
time rather than rendered frames.

The display is a 320 by 256 bitplane screen. The dashboard occupies the lower
86 rows. The active 3D view is deliberately smaller: a 256 by 144 viewport
from x=32 through 287 and y=13 through 156. The unused side space is reserved
for later static cockpit or cabinet art. Reducing the active viewport keeps
the expensive dynamic work away from pixels that do not need to change.

The project assumes 512 KB of Chip RAM and can use Fast RAM when available.
Chip RAM is for bitplanes, Copper lists, Blitter sources, PCM audio, and other
custom-chip-visible data. Fast RAM is for the game state, lookup tables, mesh
cache, renderer workspace, queues, and CPU-only calculations.

## 2. The baseline: a correct but completely serial renderer

The first renderer was intentionally straightforward. Before optimizing a
retro machine, it is valuable to establish that every primitive is correct:
which custom-chip registers it uses, where its bitmap begins, how a line's
octant is encoded, what a fill does at its boundary, and which bitplanes a
pen should affect. The early code established that foundation directly against
the Amiga hardware.

### Why a game does not draw through graphics.library

Amiga graphics.library is valuable for operating-system applications. It owns
screens, RastPorts, layers, clipping, shared Blitter access, system drawing
semantics, and other responsibilities that make applications coexist safely
with Workbench. A fullscreen game with a known bitmap layout has a different
problem: it needs deterministic control of the Copper, bitplane pointers,
display window, DMA, Blitter registers, and page flips for every frame.

Using graphics.library drawing calls for the inner game renderer would add
call and state-management overhead around extremely small operations. More
importantly, it would preserve the immediate-mode relationship: issue one
operation, let the system serialize it against other Blitter users, then wait
before depending on the result. That is a sensible safety contract for a
general desktop API. It is the wrong contract for a dedicated single-screen
game that has already taken ownership of its display and knows every memory
address it intends to touch.

The project therefore uses graphics.library only where the operating system
must participate: clean display takeover and restoration, Blitter ownership
while replacing the interrupt path, and return to Workbench. The frame
renderer itself writes the required custom-chip registers through a small,
checked primitive layer.

### The primitive library

The first practical milestone was a compact direct-register graphics library.
It provided tested building blocks rather than a complete scene renderer:

- clear a bitplane or a bounded word rectangle;
- start a one-pixel Blitter line in any Bresenham octant;
- draw polygon edges into a mask bitmap;
- use descending inclusive fill to turn those edges into a solid mask;
- copy a mask into one or more destination bitplanes for a requested pen;
- wait for a launched Blitter operation when a later operation needs its
  result; and
- validate pointers, bitmap stride, coordinates, mask bounds, and plane
  identity before touching Chip RAM.

This library was not an abstraction away from the Blitter. It was a thin,
repeatable way to program it correctly. The code made the important hardware
details explicit: 40-byte 320-pixel strides, word alignment, first and last
word masks, ascending versus descending pointer setup, minterms, modulos, and
the `BLTSIZE` write that starts a job.

### The first 3D stack built on those primitives

Once the primitives were reliable, the early 3D path was conventional:

1. Transform a model vertex from object space into camera space.
2. Rotate it, initially through general integer 3D routines.
3. Project it with perspective division.
4. Reject or clip vertices outside the viewport.
5. Backface-cull faces and sort polygons from back to front.
6. For one polygon, clear its temporary mask bounds.
7. Draw each edge into that mask.
8. Fill the mask.
9. Blit the filled mask into the requested display bitplanes.
10. Repeat for the next polygon.

It produced real wireframe and solid geometry. The project could show cubes,
tanks, shells, buildings, and a checkerboard floor. It also exposed precisely
why a correct renderer could still be too slow.

### Where the time went: `BlitWait()` after every small step

The original execution sequence was almost completely non-parallel:

```text
CPU: issue clear       -> Blitter: clear mask       -> CPU waits
CPU: issue edge 1      -> Blitter: draw edge 1      -> CPU waits
CPU: issue edge 2      -> Blitter: draw edge 2      -> CPU waits
CPU: issue edge 3      -> Blitter: draw edge 3      -> CPU waits
CPU: issue edge 4      -> Blitter: draw edge 4      -> CPU waits
CPU: issue fill        -> Blitter: fill mask        -> CPU waits
CPU: issue plane 0 copy-> Blitter: copy plane 0     -> CPU waits
CPU: issue plane 1 copy-> Blitter: copy plane 1     -> CPU waits
CPU: start next face
```

The 68000 could not transform the next object, build the next floor line,
sort faces, update enemy strategy, or prepare HUD data while it was parked in
`BlitWait()`. The Blitter was active, but the CPU was idle. Even a small
scene accumulated dozens of hand-offs per frame. A filled checkerboard made
the weakness obvious: the CPU repeatedly supervised operations that the
Blitter could have completed as a sequence.

This baseline was not wasted work. It verified the mathematics, clipping,
fill rules, pen composition, and hardware safety that the later pipeline
relies on. It also made the performance diagnosis unambiguous. The problem
was not that the Amiga lacked a Blitter; the problem was that the CPU and
Blitter were being forced to work one after the other.

## 3. From wireframe lines to solid faces

The early renderer projected integer 3D vertices and drew edges with the
Blitter line mode. This made a wireframe cube cheap and established the
essential conventions: a ground plane, a camera looking down the Z axis,
fixed-point trigonometry, and an angle lookup table.

Solid faces required a different approach. A polygon is represented by its
one-pixel edges in a temporary bitmap. The Amiga's descending inclusive-fill
mode then fills the enclosed area. That filled mask can be copied into the
display bitplanes for the polygon's pen. This is a better match for the
machine than setting pixels with the CPU.

The renderer retains ordinary triangle clipping for faces that meet the
viewport edge. The clipping path is intentionally C89-compatible for SAS/C:
bounded arrays, declarations at the beginning of blocks, and no dependence on
modern compiler extensions. Quads may become a small fan of triangles, but
the common interior case avoids that work.

## 4. Clipping: from fragile general polygons to bounded triangles

Viewport clipping looked like a small feature at first: do not let a polygon
that crosses the screen edge write beyond the bitmap. On the real A500 it
proved to be one of the most important reliability problems in the renderer.
The first general-purpose approach allowed large clipped polygons and many
intermediate vertices. It was difficult to reason about its maximum output,
made face bounds unpredictable, and caused crashes that disappeared when
clipping was removed. That was evidence of a correctness problem, not a reason
to abandon clipping.

The replacement starts from a simpler contract: the clipping unit is always a
triangle. A triangle has three input vertices, a known winding, a single pen,
and a small bounded output. Full interior quads remain quads in the fast path.
Only a face with an unprojectable vertex is split into triangles and sent
through the clipper.

### The bounded C89 clipping path

`tank_tri_clip.c` uses a fixed `TANK_TRI_CLIP_MAX` of eight temporary points.
It performs the following sequence:

1. Clip the camera-space triangle against the near Z plane before projection.
2. Project the surviving points using integer perspective arithmetic.
3. Clip the projected polygon against left, right, top, and bottom screen
   edges with a Sutherland-Hodgman style side test.
4. Triangulate the remaining bounded polygon as a fan.
5. Return ordinary three-point `TankTri` entries with their pen and depth.

Every stage checks its capacity before writing. There is no heap allocation,
no variable-size temporary structure, and no C99 declaration style that SAS/C
would reject. The output is bounded by `TANK_TRI_CLIP_MAX - 2`, so the scene
array and the atlas packer can be sized from a real maximum instead of hope.

### Reducing expensive edge cases

For a normal clipped quad, the engine uses a triangle fan. For an L-wall that
meets the viewport edge, it first calculates the true face midpoint in camera
space and creates four short triangles around it. That avoids a long diagonal
across the entire wall, produces smaller clipped bounds, and reduces the mask
area that the Blitter must clear, fill, and composite.

The clipper is invoked only when needed. Faces whose vertices project cleanly
stay on the inexpensive direct face path. This preserves normal-frame speed
while making the dangerous edge case safe. The Blitter queue independently
checks line endpoints and mask rectangles against the actual 320 by 256
allocation, providing a final hardware-facing boundary check.

### Tests and the lesson

A dedicated clipping test program exercised near-plane, left/right, top/bottom,
corner, and fully rejected triangles before the gameplay renderer was trusted
again. The lesson was broader than clipping: on a machine where a malformed
Blitter pointer can corrupt arbitrary Chip RAM, an algorithm needs a small,
provable maximum at every stage. The more elegant general solution was not the
better solution here. The bounded triangle solution was.

# Part II — Making the world visible

## 5. The floor taught the first major lesson

A checkerboard floor made rotation and movement readable, but filling every
tile as an independent polygon was much too slow. The better method was to
draw the projected grid boundaries as one-pixel Blitter lines, provide a
right-edge fill seed for each raster row, and issue a descending fill across
the floor region. The result looks like many filled tiles but pays for only
one fill operation.

The floor can also switch to line-only grid mode or sparse dots. Those modes
are useful diagnostics: they show whether a frame-rate problem belongs to
floor setup or to objects entering the scene. Sparse dots improve the empty
scene peak substantially, while the close-object low point is governed mostly
by face composition and scene preparation.

## 6. Copper as a visual processor

The Copper supplies the sky and floor atmosphere with almost no 68000 cost.
It changes colours down the raster to create a deep-blue sky, a warm horizon,
and the floor's grey progression. The lower dashboard has its own palette
transition.

PAL and NTSC required more than changing a refresh rate. PAL and NTSC expose
different vertical display windows. The game preserves the complete dashboard
on NTSC by sacrificing upper sky rows. The Copper transition to dashboard
colours must occur at the true visible boundary, with an NTSC adjustment to
avoid grey playfield rows at the bottom of the view.

The current Copper list also changes bitplane depth at the dashboard boundary.
The game view uses three planes; the pre-rendered dashboard IFF remains a
two-plane asset. This keeps the dashboard stable while allowing a richer
palette above it.

## 7. Time became part of the renderer contract

The game initially behaved differently on an A500 and on a fast emulator.
Frame-based movement made a high-frame-rate machine play too quickly, while a
slow frame on the A500 produced short real-world motion. A game loop must not
use its rendering rate as its clock.

The final approach reads the CIA timer-of-day field counter between frames and
converts its PAL or NTSC refresh ticks into elapsed milliseconds. Every system
then consumes that elapsed interval: player acceleration, braking, turning,
enemy steering, reload delay, projectile travel, audio state, and explosion
particles. A long frame creates a larger next simulation step instead of
slowing perceived movement.

Enemy planning does not need to run at frame rate. It runs at a deliberately
low decision cadence, while motion is integrated continuously between
decisions. This gives the tanks more believable inertia and saves CPU time.

## 8. The tank is a game-specific mesh, not a general-purpose model

The tank is three yaw-only cuboids: hull, turret, and gun. The game never
needs pitch or roll, so the renderer avoids general rotation. Precomputed yaw
geometry and fixed-point sine/cosine tables remove recurring 3D work from the
inner loops.

The renderer chooses one candidate from each opposite face pair before face
assembly. A tank seen from outside normally needs its top and two side
surfaces, not all six faces of every cuboid. This is a game-specific culling
rule layered on top of the normal face test.

A distance mesh keeps only the hull near the far view edge. The cutoff stays
beyond the normal combat stand-off range so the turret and gun remain visible
during actual engagements. A subtle but important model audit found that the
full tank claimed 18 faces while its material array had only 16 entries. The
missing gun side faces caused reads past the array and explained an apparently
transparent gun. Restoring all 18 faces made the mesh deterministic again.

## 9. Real colours versus stipple

An earlier palette used two bitplanes and an alternating one-pixel stipple
source to imply dark versions of colours. It was an authentic Amiga visual
technique, but every stippled face required extra source handling and made the
objects partly reveal the gradient beneath them.

The current game view uses three planes and eight pens:

| Pen | Use |
| --- | --- |
| 0 | Sky or floor background, controlled by Copper |
| 1 | Mid-grey floor grid, floor checker, dots, and normal stars |
| 2–3 | Dark and light blue hull sides |
| 4–5 | Dark and light red turret and shell sides |
| 6–7 | Dark and light green gun sides; pen 7 also supplies the hull roof |

The dashboard retains its established two-plane grey palette. Three gameplay
planes add 20 KB of double-buffered Chip-RAM storage, while removing the
permanent stipple source releases 10 KB. The net Chip-RAM change is 10 KB.

The cost is most visible for a very close, large tank: every face now needs a
third destination-plane composite. That is an intentional design trade. At
the intended engagement distance, the richer colours remain practical on an
A500; point-blank combat is both less interesting and more expensive.

# Part III — Making the machine work in parallel

## 10. The key performance breakthrough: treat the Blitter as a second processor

A stock Amiga 500 has two very different engines that can contribute to a
frame. The 68000 is good at decisions: simulation, transforms, culling,
projection, sorting, and constructing register values. The Blitter is good at
repetitive bitmap work: clears, lines, fills, masks, and copies. A renderer
that asks the CPU to wait after every Blitter launch leaves one of those engines
idle almost all the time.

The important breakthrough was not merely "using the Blitter." It was turning
the Blitter into a queued worker that progresses through a frame stage while
the CPU prepares the next stage.

### The old serial pattern

A conventional immediate-mode polygon renderer tends to do this for each
face:

1. Wait for the previous Blitter job.
2. Clear a temporary mask.
3. Wait.
4. Draw one edge.
5. Wait.
6. Draw another edge.
7. Wait.
8. Fill the mask.
9. Wait.
10. Copy the mask into each destination bitplane.
11. Wait, then begin the next face.

It is correct, but it serializes the machine. Even though the custom hardware
is busy changing memory, the 68000 cannot advance the frame. The apparent
frame rate becomes the sum of every CPU calculation and every Blitter wait.

### The interrupt-driven job queue

The final renderer builds a list of complete Blitter register sets in Fast
RAM. A job records source pointers, destination pointers, modulos, masks,
minterms, line parameters, and size. The small `tank_blit_irq.asm` level-three
interrupt server acknowledges the completed Blitter interrupt, loads the next
job's registers, starts it by writing `BLTSIZE`, and returns immediately.

The main program therefore submits a batch once. The Blitter then advances
through the batch without a C function call or CPU polling step between jobs.
The CPU is free to run until a real dependency appears: it waits only when it
needs pixels that the active batch is still writing, or before a buffer is
shown to the player.

This distinction is central. The queue does not make a blit itself faster;
the custom hardware still moves the same words. It removes the dead time
between independent blits and gives the 68000 the Blitter's run time for
useful preparation work.

### Frame stages running in parallel

The resulting frame is a small pipeline rather than one long drawing loop.

1. The CPU queues the compact playfield clear, floor boundaries, right-edge
   checkerboard seeds, and the optional descending fill.
2. The Blitter begins that batch.
3. While it runs, the CPU updates camera-space positions, performs yaw-only
   culling, projects vertices, clips edge cases, creates faces, and orders
   the visible objects.
4. The CPU waits only once the next stage actually needs the cleared drawing
   area.
5. It submits the polygon-atlas edge and fill batch.
6. While the Blitter builds the atlas, the CPU prepares the alternate floor
   cache, dashboard state, and explosion-particle data.
7. The CPU submits final face-composite and HUD batches, then waits before
   page flipping the completed buffer.

The renderer has an explicit ownership rule at every hand-off. A CPU stage
may write a structure only when the interrupt handler cannot still consume it.
Likewise, direct CPU pixels such as dashboard needles and explosion particles
wait until the queued operations that own those bitmap rows have completed.
This rule was essential to eliminate crashes and corrupted frames while
keeping the parallelism.

### Batch boundaries are the actual design work

An interrupt-driven queue is necessary, but it is only a delivery mechanism.
The difficult and valuable work is deciding *what belongs together* in a
batch, *when it is safe to publish*, and *what the 68000 can usefully do until
that batch completes*. A poorly chosen queue can still leave the CPU idle: it
may contain only a few tiny jobs, start after its dependent CPU work is
already complete, or monopolise a bitmap the CPU needs immediately.

The final frame has three deliberately different phases.

| Phase | Jobs intentionally grouped together | Why the group works | 68000 work bought by the batch |
| --- | --- | --- | --- |
| Background | Back-buffer clear, floor boundaries, checkerboard seeds, optional fill | These jobs all establish a new playfield and need no current-frame object geometry | Input, elapsed-time simulation, enemy update, transform, cull, projection, clipping, face order |
| Mask generation | Atlas clear, every surviving face edge, strip fills | The jobs all write the private atlas; face masks have no value to the screen until the fill phase is complete | Dashboard values, radar state, particles, floor cache and final composite descriptors |
| Final image | Atlas-to-plane face composites, sight lines, final HUD operations | These jobs create the image that will be displayed; they must complete before page flip | Only work that does not alter the active back buffer, plus preparation for the following frame |

Each boundary follows four questions:

1. **Do all jobs in the group operate on data that is already final?** A queue
   must not point to a projected vertex list or rectangle that the CPU will
   still change.
2. **Can the Blitter execute the jobs in this order without a CPU decision
   between them?** Edge lines followed by fills meet this rule because the
   list already contains the required register values and bounds.
3. **Does the batch run long enough to hide meaningful CPU work?** A batch of
   one line is correct but gains little; a floor or an atlas strip gives the
   CPU a substantial independent window.
4. **What is the first true dependency?** The CPU need not wait for a batch
   merely because it exists. It waits only before it reads or overwrites that
   batch's output, reuses its source data, or displays the destination page.

That analysis explains why simply putting every Blitter operation into one
huge list would be worse. A monolithic list delays the point at which the CPU
can submit useful work whose inputs have just become ready, makes failures
harder to isolate, and increases the span during which buffer ownership is
ambiguous. Conversely, a queue split after every line pays interrupt and
publication overhead while exposing almost no overlap. The useful unit is a
phase with a shared destination, a known internal order, stable descriptors,
and enough Blitter duration to cover a real piece of CPU preparation.

This is the main systems lesson of the renderer. Performance did not come
from declaring the Blitter asynchronous. It came from treating the frame as a
dependency graph and arranging its graph into phases that keep both processors
busy without allowing either to race the other.

### Polygon atlas strips

The mask atlas is the second half of the gain. A filled polygon normally
requires a mask clear, several edge lines, and a fill. Repeating a full-screen
clear and fill for each face wastes large amounts of Chip-RAM bandwidth.

Instead, the renderer gives every visible face a small rectangle in a shared
off-screen mask bitmap. Faces are packed into horizontal shelves, called atlas
strips. An empty 16-pixel word separates neighbouring rectangles. That guard
word prevents an inclusive fill from carrying into the next polygon even when
a face narrows to a single-pixel tip.

The batch then does the following:

1. Clear the mask atlas once.
2. Draw all face edges in their assigned atlas rectangles.
3. Run one descending fill for each occupied atlas strip, rather than one
   fill for every polygon.
4. Copy each filled face rectangle from the atlas to the correctly ordered
   place in the visible bitplanes.

The atlas does not change painter ordering. Its purpose is to make mask
generation dense and cheap. Once the atlas is filled, its rectangles are
composited back to the screen in the face order chosen by the renderer.

For unusually large or fragmented close faces that cannot fit into one packed
atlas, the renderer falls back to a queued per-face dependency chain. It is
slower, but remains interrupt-driven and bounded; it avoids returning to the
old CPU-wait-after-every-operation design.

### Why this mattered on real hardware

The A500 did not gain performance from one magic micro-optimization. It gained
because the CPU and Blitter stopped taking turns unnecessarily. The floor
batch gave the CPU time to assemble the scene. The atlas batch gave it time to
prepare the next floor cache, dashboard, and particle work. Final compositing
and HUD output became a compact closing stage instead of many scattered waits.

This is why the renderer's later frame-rate improvements felt meaningful even
though the game still draws the same kind of floor and tanks. The machine was
finally allowed to overlap its two useful processors. The remaining low-end
slowdown with a very close solid tank is honest bitmap bandwidth: more covered
pixels and three destination planes require more Blitter work. The pipeline
ensures that cost is paid where it is unavoidable, instead of wasting extra
68000 time around it.

## 11. Lookup tables, fixed point, and deliberate simplifications

The renderer earns much of its speed before it reaches the Blitter. It does
not attempt to be a general 3D engine at runtime. The game has a flat world,
upright rigid objects, a fixed-height camera, and rotation only around the Y
axis. Once those facts were accepted as design rules rather than limitations,
many costly general calculations disappeared.

### The yaw-only world

Player tanks, enemies, shells, walls, camera motion, and the floor all live
on the X/Z plane. Object height is fixed, the camera does not pitch or roll,
and the only continuous orientation is yaw. A general 3 by 3 matrix transform
would calculate terms that are always zero or one. The game instead uses the
two equations:

```text
camera_x = x * cos(yaw) - z * sin(yaw)
camera_z = x * sin(yaw) + z * cos(yaw)
```

That rule also supports fast game-specific face selection. For each tank
cuboid, only the top, one Z-facing side, and one X-facing side can be visible.
The renderer selects those candidates before polygon assembly. It does not
build, sort, or rasterize all six faces and then discard most of them.

### The 1,024-position angle table

Yaw uses 1,024 positions per turn, giving a 10-bit angle instead of the
coarser early table. `M3DSin()` and `M3DCos()` return signed Q14 values: 16384
represents 1.0. The optional 1,024-entry Fast-RAM sine table provides direct
lookups; a built-in quarter-wave table remains a safe fallback when Fast RAM
is unavailable.

The table drives more than visible rotation. The same lookup values drive
player movement, enemy steering, spawn locations, projectile direction,
camera transformation, floor projection, explosion distribution, radar
rotation, dashboard needle motion, and star drift. Reusing a single angular
representation eliminates repeated trigonometry and keeps visual and gameplay
orientation consistent.

### Fixed point instead of floating point

The 68000 has no floating-point unit. More importantly, floating-point library
calls would be far too expensive for per-vertex and per-frame work. The game
uses integer fixed point throughout:

- **Q14** stores trigonometric values and yaw transform coefficients.
- **Q8** carries fractional time-scaled movement, acceleration, and turn
  accumulation until a whole world or angle unit can be committed.
- **Q12** stores projection scales consumed by the assembly projector.
- **Q19** stores reciprocal depth precision before projection rounding.

Many divisions have been replaced with right shifts. The C helper for signed
shifts deliberately negates negative values before shifting, preserving
truncation toward zero rather than relying on a compiler's signed-right-shift
behaviour. This avoids accidental `DIVS` helper calls and keeps C89 behaviour
predictable. Divisions that remain are paid only at setup or bounded
frequencies, such as building reciprocal tables or converting a short elapsed
time interval.

### Reciprocal-Z projection tables

Perspective projection normally requires a divide by depth for every vertex:

```text
screen_x = center_x + focal_length * camera_x / camera_z
screen_y = center_y - focal_length * camera_y / camera_z
```

The renderer precomputes reciprocal values for depths 16 through 1,100. A
projection becomes a lookup and a multiply, followed by a fixed-point shift.
A second table stores the focal-length-adjusted Q12 scale used by the assembly
fast path. Very near or unusually distant vertices use a safe C fallback;
ordinary visible tank geometry stays on the table path.

The table makes perspective both faster and more stable. It also supplies a
natural place to reject invalid near-plane depths before they reach a Blitter
line or fill operation.

### Precomputed yaw geometry in Fast RAM

Each tank mesh is rigid. Rotating the same vertices with the same yaw every
frame repeats work that can be moved to setup time. The engine caches yawed
vertex positions for each of the 1,024 angles of the tank, far tank, wedge,
far wedge, wall, and shell meshes. The cache lives in Fast RAM and has six
slots, one for each active mesh type.

At frame time, a cached vertex needs only camera translation and projection.
It avoids the four signed yaw multiplications that a fresh X/Z rotation would
otherwise perform per vertex. The cache is a deliberate memory-for-time
exchange: it relies on optional Fast RAM and falls back safely if allocation
fails, while preserving scarce Chip RAM for the display system.

### Complete table and cache catalogue

The word “table” hides several different mechanisms. A true lookup maps an
input directly to a precomputed result. A cache stores prior work keyed by a
state value. A schedule or command buffer avoids repeated setup but is neither
a lookup nor a cache. The book should distinguish them.

| Structure | Kind | Key and result | Lifetime and placement | Work avoided |
| --- | --- | --- | --- | --- |
| `quarter_sine[65]` | Immutable lookup | Quarter-wave sample to signed Q14 sine | Compact static fallback, always present | General trigonometry and a full table in scarce RAM |
| `fast_sine[1024]` | Expanded lookup | 10-bit yaw to signed Q14 sine | Built in Fast RAM at start when possible | Quadrant/reflection/interpolation on every trig call |
| `M3DCos()` | Derived lookup | Yaw plus a quarter turn to sine | Reuses the sine table; no cosine array exists | A duplicate 1,024-entry table |
| `reciprocal[0..1100]` | Projection lookup | Z to `round(2^19 / Z)` | Fast RAM or BSS fallback, built at start | Per-vertex perspective division at normal depths |
| `projection_scale[0..1100]` | Assembly lookup | Z to Q12 scale for the fixed focal length | Stored beside reciprocal; zero below assembly near Z | Reciprocal scaling work in the assembly projector |
| Six `yaw_cache` slots | Generated geometry cache | Mesh, yaw, vertex to yawed local `Vec3D` | Prebuilt in Fast RAM for the active tank, far-tank, wedge, far-wedge, wall, and shell meshes | Four signed X/Z yaw multiplies per vertex per frame |
| `TankCachedLine` arrays | Endpoint-keyed register cache | Line endpoints to octant, error, modulos, control words, size | Fast-RAM renderer work block | Rebuilding Bresenham setup for unchanged edges |
| Two `TankGrid` slots plus `FloorGridCache` | Double-buffered generated cache | Player X/Z, yaw, floor mode to projected grid | Fast-RAM work; one slot may be live in the queue | Unchanged floor projection and queue races on mutable floor data |
| `floor_seeds[]` | Generated seed vector, not lookup | Floor row to right-edge checker parity | Fast-RAM current-frame work | Per-row parity decisions during fill setup |
| `TankFloorDiv32By16()` | Guarded hardware operation, not a lookup | Bounded 32-bit floor-intersection numerator and 16-bit divisor to a signed quotient | Tiny 68000 assembly routine | General SAS/C long-division helper calls; neutral whole-frame FPS result so far |
| `tank_gradient[]` | Copper schedule, not lookup | Raster row to colour-register changes | Static source data copied to the Copper list | CPU palette changes every scanline |
| Eight-entry gameplay palette | Fixed pen map | Pen to 12-bit Amiga colour | Static Copper-patch data | Repeated palette construction and ambiguous materials |
| `TankBlitQueue.job[]` | Command buffer, not lookup | Submission order to full Blitter register set | Fast-RAM, immutable once published | C polling and register setup between Blits |

The testing rule depends on the kind. Lookup tables need endpoint, symmetry,
scale, and out-of-range tests. Caches need invalidation tests: change yaw,
camera position, floor mode, or line endpoint by one unit and ensure stale
results are not reused. Copper schedules and Blitter command buffers need
ownership tests: the CPU must not revise data while custom hardware consumes
it.

Mesh vertices and faces are source geometry, not lookup tables. Explosion
radii are generated from elapsed time for each effect rather than selected
from a radius table. Radar, dashboard, and profiling arrays hold current-frame
state. That distinction prevents the book from treating every array as the
same kind of optimisation.

### Table design rules used by the engine

Every table has a stated input domain and a safe outside case. Angles are
masked to the 1,024-entry yaw range. Depths below the near limit receive zero
assembly scale; depths beyond 1,100 use the slower but correct C projection
fallback. The yaw cache has six slots because the game has six prebuilt mesh
types; allocation failure selects the tested uncached path. The line cache
compares every endpoint before reuse. The floor cache key includes X, Z, yaw,
and filled/line mode, and has two slots because one can be owned by a live
Blitter batch.

The units remain visible throughout the source and this book: trig is Q14,
reciprocal depth Q19, assembly projection scale Q12, and time-scaled motion
Q8 until committed to world or angle units. These labels make each table safe
to alter rather than merely fast.

### Where assembly earns its place

Assembly was used after a C implementation made the algorithm clear and either
profiling identified a repeated hot loop or a bounded target-hardware operation
could be isolated and measured. `tank_fast3d_asm.asm` supplies:

- a paired yaw-product helper;
- a yaw-and-project path for uncached geometry;
- a cached-yaw projection path; and
- Q14 and Q12 signed-rounding shifts.

The assembly routines preserve SAS/C calling conventions and are selected only
when the active view has the focal length for which their projection-scale
table was built. C retains the authority for clipping, unusual depth values,
table initialization, and fallback behaviour. `tank_floor_asm.asm` is a
separate, guarded arithmetic experiment: it was visually correct and neutral
at whole-frame FPS, so it is retained as a documented target-specific choice,
not cited as proof that every assembler substitution improves a game. This
keeps hand-written assembly small, testable, and tied to stated evidence.

### The multiply, divide, and shift audit

On a 68000, multiplication and especially division must be treated as visible
costs. The project did not blindly replace every multiply with a shift; that
would change the game whenever the scale is not a power of two. Instead, it
audited where arithmetic occurs and applied three rules.

First, values with a power-of-two scale use fixed-point shifts. Q14 yaw
products divide by 16,384 through a signed shift. Q8 time fractions divide by
256 through a signed shift. The C helper negates a negative value before
shifting, preserving truncation toward zero rather than trusting a compiler's
signed-right-shift behaviour.

Second, a non-power-of-two division is moved out of a hot loop whenever
possible. Elapsed time is converted to one Q8 scale per bounded simulation
substep; the resulting movement, turn, and acceleration updates use shifts.
Reciprocal-Z projection moves depth division to table construction. Floor seed
generation carries a quotient and remainder from row to row instead of
dividing for every floor pixel. Shell-wall impact is found at fire time rather
than re-searched every frame.

Third, a multiply that cannot disappear is shared. Camera sine and cosine are
read once per frame and reused for every object, shell, particle origin, and
radar calculation. Cached yaw geometry removes four yaw multiplications per
vertex. Squared X/Z distances compare against pre-squared limits and avoid the
square root entirely. The result is a smaller set of necessary multiplications
in well-defined places, rather than a claim that multiplication vanished.

**Before — a division in the repeated update path:**

```c
position += speed * elapsed_milliseconds / 20;
```

**After — calculate one fixed-point scale, then use shifts for each rate:**

```c
scale = time_scale(elapsed_milliseconds);    /* one bounded divide */
motion = shift_toward_zero((LONG)speed * scale, 8);
position += motion;
```

The real code also carries Q8 remainders so that small movements are not lost
on a fast frame or exaggerated on a slow one.

### Backface culling: use the geometry the game actually has

A general 3D backface test constructs a normal and evaluates a three-axis dot
product against the view direction. That is appropriate when an object can
pitch, roll, or have arbitrary sloped faces. Tank objects in this game are
upright cuboids. Their side normals have no useful Y component, and their
top/bottom normals have no useful X or Z component.

The tank culler therefore uses two cheaper cases. For a horizontal surface,
facing depends only on the Y relation. For an upright side, the normal and
camera relation are evaluated in X/Z. The cuboid-pair rule goes further: once
the camera's local X and Z signs are known, the renderer chooses one face from
each opposite pair before detailed culling. The hidden partner is never
assembled, sorted, or sent to the atlas.

**Before — general normal and three-axis view test:**

```c
normal = cross_product(edge_a, edge_b);
visible = dot_product(normal, camera_to_face) < 0;
```

**After — choose a face pair, then evaluate only the active plane:**

```c
face = camera_z >= 0 ? z_plus_face : z_minus_face;
visible = normal_x * camera_x + normal_z * camera_z < 0;
```

A screen-space cross-product test was considered:

```text
(x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
```

It can be useful in another renderer, but here it requires projecting the
vertices before culling. It cannot avoid the transforms, reciprocal-projection
lookups, and edge handling that camera-space culling already avoids. It was
not expected to produce a statistically meaningful win for this flat,
yaw-only game, so it remains an interesting alternative rather than the
default path.

### Other small optimizations that compound

None of the following alone transforms the frame rate. Together they remove
enough work to matter on a 68000.

- **Early object rejection:** a conservative X/Z view test rejects an object
  before its yaw cache, vertex projection, or face setup is touched.
- **Distance mesh:** tanks near the far view edge use a hull-only mesh. The
  cutoff stays beyond normal combat distance so it does not hide gameplay
  features such as the gun.
- **Per-object sorting:** each object's faces are sorted locally. A full
  all-face sort is used only when projected object bounds overlap.
- **Pair culling:** opposite cuboid faces are known pairs, so choosing one
  candidate avoids building work for its hidden partner.
- **Cached Bresenham data:** line endpoints that have not moved reuse their
  octant, error term, modulos, and control words instead of recalculating
  them.
- **Double-buffered floor caches:** one immutable floor-grid slot can feed the
  active batch while the CPU prepares the other for a later frame.
- **Bounded enemy routing:** planning uses a small fixed candidate set and a
  low decision rate. Collision and projectile-wall work are reduced to the
  necessary X/Z tests; a shell's static wall stop is determined when fired,
  not repeatedly re-searched each frame.
- **Compact viewport:** only the 256 by 144 gameplay rectangle is cleared and
  dynamically rendered. The dashboard and future side art do not consume
  per-frame fill bandwidth.

These choices establish an important rule for the project: optimize the work
that must happen for every visible frame, then simplify game decisions so that
unseen or irrelevant work is never scheduled.

## 12. Bitplanes, stipple, colour, and the pixel-budget trade

The change from two gameplay bitplanes with stipple to three real bitplanes
was not merely a palette decision. On an Amiga, every extra bitplane changes
the amount of bitmap memory that must be cleared, composited, fetched, and
displayed. The choice belongs in the performance design, not only in art
direction.

### Two planes and stipple

Two planes provide four pens. The early renderer used a repeating alternating
pixel source to make a dark version of a colour. One raster row used an
on/off pattern and the next used its inverse. When that source was combined
with a filled face mask, the eye read it as a darker shade rather than as a
separate flat colour.

The technique is visually authentic and uses only two destination planes, but
it has costs:

- Each face is still composited into both display planes.
- The Blitter needs the face mask, the stipple source, and the existing
  destination data for a stippled composite.
- A stipple source consumes permanent Chip RAM.
- A dark face deliberately exposes background pixels between stipple dots.
  That becomes distracting when a changing Copper floor gradient shows
  through an object that ought to look solid.

Stipple can be the right decision for a wireframe-heavy game or a renderer
with very little Chip RAM. It was a useful stage in this engine because it
proved that richer shading was possible before committing to a third plane.

### Three planes and eight direct pens

Three planes provide eight pens. In the current game, pen 0 belongs to the
Copper-controlled background, pen 1 is mid-grey, and pens 2 through 7 provide
two blue, two red, and two green shades. Faces are opaque flat colours. There
is no stipple source and no deliberate transparency through the hull, turret,
gun, or shells.

The direct three-plane composite is simpler in one sense: it combines a face
mask, a constant pen bit, and the destination. It avoids a fetched alternating
stipple bitmap. But it must run once for every destination plane, so a face
requires three output-plane passes rather than two.

For a useful rule of thumb, a direct masked copy reads a mask word and a
destination word, then writes a destination word. A three-plane face therefore
has roughly three such destination passes. The old two-plane stipple path had
two destination passes but also fetched a stipple word in each pass. The exact
cycle count depends on the Blitter minterm and memory contention, yet the
important conclusion is clear: three planes cost more on large covered faces,
while stipple costs additional source bandwidth and produces a different look.

### The width × height reduction made the palette viable

Pixel work grows with the product of width and height, not with either
dimension alone. The older 320 by 170 gameplay region contained 54,400 pixels.
The current 256 by 144 dynamic viewport contains 36,864 pixels: 17,536 fewer,
or about a 32 percent reduction in the pixel domain that must be cleared and
redrawn.

The comparison becomes especially revealing when bitplanes are included:

| Dynamic region | Pixels | Bitplanes | Plane-pixels cleared per frame |
| --- | ---: | ---: | ---: |
| Earlier view | 320 × 170 = 54,400 | 2 | 108,800 |
| Current view | 256 × 144 = 36,864 | 3 | 110,592 |

The compact three-plane viewport clears only about 1.6 percent more plane
pixels than the larger two-plane gameplay region. Put another way, the 32
percent width-times-height reduction almost pays for adding a 50 percent third
plane during the full-view clear. That was the key enabling trade.

The smaller viewport also uses a focal length of 128 rather than 160 while
preserving the same horizontal field of view. At the same world depth, an
object is about 80 percent as wide and high in pixels, or roughly 64 percent
of the filled area. This is why a normal-range tank can retain real colours
without always paying the worst three-plane polygon cost.

### Where the cost remains visible

The viewport reduction helps every full-area operation: clearing, floor work,
and large atlas rectangles. It cannot eliminate the cost of a tank that fills
a large fraction of the view. A close solid tank creates large masks and must
be copied to all three planes. That is why the measured low frame rate falls
when point-blank combat produces large polygons, while normal stand-off
combat remains much faster.

The game design now supports the renderer. Enemies prefer a medium standoff
range, which gives the player room to manoeuvre and keeps normal polygon areas
reasonable. The result is not a trick that hides lost work; it is a conscious
exchange between colour richness, readable combat distance, and the A500's
finite Chip-RAM bandwidth.

### A reusable decision framework

For later scenes and games, choose the display depth by asking four questions:

1. How much of the screen changes every frame?
2. How much of that changing area is covered by opaque polygons?
3. Does a stipple pattern improve the intended art, or merely compensate for
   missing palette entries?
4. Can a smaller dynamic viewport, a narrower field, or static border art
   free enough pixel budget for an additional plane?

The answer may still be two planes for a faster game. In this tank game,
three planes became worthwhile because the compact viewport, stand-off design,
and asynchronous rendering pipeline gave the additional colours room to live.

## 13. Enemy strategy is also a rendering optimization

Enemy behaviour is deliberately designed around the A500 rather than treated
as free gameplay code. The player does not benefit when an enemy recalculates
an ideal path, heading, and firing solution fifty times per second. That extra
CPU work is expensive, makes the opponent unnaturally perfect, and can drive
the tank into point-blank range where the renderer must draw its largest,
slowest polygons.

The game separates an enemy's **decision rate** from its **motion rate**. The
enemy thinks every 200 milliseconds, or 5 Hz. Between decisions, it turns,
accelerates, brakes, and moves according to the same elapsed-time simulation
used by the player. A slow rendered frame still advances the enemy by the
correct real-time amount; it does not make the tank behave in 5 Hz steps.

### Three levels of decision

The AI has three deliberately bounded layers.

1. **Five-Hz steering and throttle decisions.** The enemy compares its
   current heading with a navigation point and chooses left, right, or neutral
   steering. A pair of enter/leave steering bands prevents the old rapid
   left-right reversal that made tanks appear to wobble. Throttle is allowed
   only in a broad forward-facing cone.
2. **Level-scaled target snapshots.** The enemy does not continuously lock on
   to the player's exact current coordinates. It refreshes its aim point on a
   level-dependent timer, from a forgiving 1,400 ms at level one down to
   200 ms in the final level. The tank therefore corrects an old decision
   rather than following the player with perfect pursuit.
3. **A compact routing check.** If the direct route to the aim point intersects
   an L-wall, the router tests one clearance corner at a time. It examines a
   fixed four candidates per wall, selects the cheapest visible candidate, and
   can reconsider after reaching that corner. It replaced a much more general
   graph search with a bounded, predictable cost.

The separation makes the lower level tanks readable. They can make a sensible
move, commit to it briefly, and then correct. Higher levels become harder by
shortening the target-refresh and firing intervals and increasing motion and
turn capability, rather than by running a heavyweight planner more often.

### A standoff ring, not a collision course

The navigation point is a recent snapshot of the player's location, but it is
not a command to drive into the player's hull. The enemy applies a squared
distance stop rule before it reaches that point. The preferred separation is
800 world units at level one and decreases through the levels to 560 units.
Squared distances avoid a square root in the planner.

That produces an effective standoff ring around the player. The enemy turns to
gain a firing angle, approaches when outside the ring, slows within it, and
fires only inside a narrow heading cone after its reload interval. Walls can
move its short-term navigation point to a clearance corner, but the same
distance rule still prevents the desired result from becoming a point-blank
ram.

This has three benefits at once:

- The player has time to dodge shells, turn, use cover, and make an aiming
  decision.
- The game avoids the frustrating sense that an enemy has perfect knowledge
  and instantaneous control.
- Normal combat keeps enemy tanks smaller on screen, reducing face-mask area,
  atlas occupancy, three-plane compositing bandwidth, and the chance of the
  close-object fallback path.

### CPU cost as an explicit gameplay budget

The AI cost is bounded by small constants: a 5 Hz planner, a level timer for
target refresh, a fixed four-corner test per wall, direct X/Z collision checks,
and a small number of enemies. It avoids dynamic route graphs, all-pairs path
search, continuous line-of-sight scans, and per-frame shell-wall searches.

Shells are a good example. A shell travels in a straight line, so its first
static wall hit is found once when it fires, using a bounded binary search.
The result is stored with the shot. Subsequent frames simply integrate its
position and compare its elapsed life with that precomputed stop time.

The broader lesson is that enemy intelligence and rendering cost cannot be
separated on a machine this constrained. A strategy that seeks a useful
combat distance is both better game design and a way to spend CPU and Blitter
time where the player can see and enjoy it.

# Part IV — Turning a renderer into a game

## 14. Direct pixels and the dashboard

The handful of pixels where the CPU is the better tool stay CPU-side:
explosion particles, stars, dashboard pips, radar blips, needles, and ready
lights. They are bounded to their correct bitplane regions and only occur
after the queued renderer has released the affected bitmap.

The dashboard is a two-plane IFF loaded before the game takes over the
display. Dynamic elements are XORed into both back buffers, so page flipping
does not erase gauges or radar. It contains a bidirectional speed needle,
reload-ready indicator, health pips, and a circular radar.

## 15. From WAV references to Paula-ready sound

Sound began with ordinary WAV reference files. Those were convenient sources
for auditioning effects on the development machine, but they were not files
Paula could play directly. The conversion workflow used Codex to resample the
reference sound, convert it to mono signed 8-bit PCM, and write raw even-byte
Amiga sample data. The resulting `.pcm` files can be copied directly into
Chip RAM and used as Paula DMA sources without an in-game decoder.

The game loads four prepared assets: a looping engine sample, a tank shot,
a short hit, and a larger explosion. The source WAVs remain useful creative
masters; the PCM files are purpose-built runtime assets with known byte sizes.
This turns sample loading into a simple file read and makes Chip-RAM budgeting
explicit rather than dependent on a compressed or streaming audio format.

### A modern sound library, prepared for a period machine

This is one place where a modern development environment changes the creative
process without changing the Amiga runtime. A large library of ordinary WAV
files can serve as a sound-design source bank. The author can audition many
candidate engines, cannon reports, impacts, mechanical sounds, and explosions
at full quality, select the one that fits the game, then ask Codex to prepare
several Amiga-ready variants. The A500 receives only the small raw asset it
needs; it does not pay for decoding, resampling, mixing, or a general audio
format at runtime.

The conversion pass is deliberately mechanical and reproducible:

1. Start with a WAV reference master and identify its gameplay role.
2. Trim silence and isolate the useful attack, body, and decay.
3. Convert stereo to mono when necessary, with a level that survives
   downsampling.
4. Resample to a rate appropriate to the effect, rather than applying one
   expensive rate to every sound.
5. Normalise or deliberately leave headroom for the Paula channel volume.
6. Quantise to signed 8-bit PCM, pad to an even byte count, and save raw
   `.pcm` data.
7. Record byte count, playback period, channel, loop policy, and expected
   duration in the asset table.
8. Audition the result on the actual target machine and keep the reference WAV
   so another variant can be made later.

The sample rate is a design decision, not an automatic quality setting. A
short sharp firing transient may benefit from more bandwidth than a low,
continuous engine rumble. A long explosion may need its tail shortened before
it needs more samples. The right question is not “what is the highest rate?”
but “what does the player need to recognise, at what duration, within the
Chip-RAM and DMA budget?”

| Gameplay role | Source-bank search quality | Runtime treatment |
| --- | --- | --- |
| Engine idle/run | A loopable mechanical body with no obvious seam | One prepared loop; period and volume vary with speed |
| Player/enemy fire | A clear attack that reads through engine noise | Short one-shot on its assigned channel |
| Shell impact | A compact dull strike | Shorter, quieter one-shot with no loop |
| Tank destruction | A broader low-frequency body plus debris character | Longer one-shot, stopped explicitly after its intended duration |

Codex is useful here because the conversion can be expressed as a repeatable
asset request rather than an opaque one-off edit: “make a mono signed 8-bit
PCM version of this WAV, trim to this duration, generate three sample-rate
options, and report the byte size and estimated playback duration.” The human
then makes the important judgement by listening on the A500. The result is a
practical sound pipeline: a modern collection of expressive source material,
period-correct prepared assets, and no runtime cost beyond Paula DMA.

Paula channels are assigned by purpose: channel 0 carries shots, channel 1
carries hits, channel 2 carries destruction, and channel 3 carries the engine.
The engine is allowed to loop and its period and volume change with tank speed,
including a quieter idle at standstill. The other channels are one shots.
Their DMA is deliberately disabled after elapsed-time durations shorter than
the hardware loop point. That detail matters: the first real-hardware version
allowed firing and explosion samples to repeat, and repeated audio activity
could make the game appear locked.

Audio follows the same timing rule as movement. Playback stop times and engine
changes consume elapsed milliseconds, so a slow rendered frame does not leave
a shot sound playing for several visual frames longer than intended. The
chapter belongs in the rendering story because PCM data competes for Chip RAM,
Paula DMA competes for attention, and reliable one-shot control is part of
keeping the whole game responsive.

## 16. Reliability work mattered as much as speed

The project encountered failures that only appeared on real hardware:
keyboard loss, corrupted rendering, exit-time Software Failure dialogs,
dashboard movement, cursor restoration failures, and memory damage that could
appear after a normal game session. Each was treated as an architecture
problem rather than masked by a delay.

The stable design reserves the system Blitter before taking over the custom
interrupt, drains pending work, restores interrupt and DMA state in the right
order, and returns the Workbench view and cursor cleanly. Raster destinations
are checked against the actual 320 by 256 allocation, not merely against the
Blitter's theoretical maximum. The use of a static `DemoVideo` structure and
a Fast-RAM renderer workspace also avoids stressing SAS/C's small task stack.

## 17. Current rendering frame

1. Read input and elapsed time.
2. Update game state, sound state, projectiles, enemy movement, and reloads.
3. Queue compact playfield clears and the selected floor mode.
4. While the Blitter works, transform, cull, project, clip, and order scene
   faces in Fast RAM.
5. Add stars, floor dots if selected, and prepare the packed mask atlas.
6. Fill atlas strips and composite their faces into the three gameplay planes.
7. Apply CPU explosion pixels and update the dashboard for the back buffer.
8. Queue final HUD lines, wait for the final true dependency, and swap buffers.

This structure is the foundation for later levels. It is useful beyond this
game because it separates general 3D machinery from decisions that are valid
only for a flat, yaw-only tank game.

## 18. Where the game can go next

The engine is ready for game design to catch up with the renderer. Possible
level families include:

- Open-range duels with increasing enemy aim, turn rate, and projectile speed.
- Maze levels formed from shootable L-walls, where a hit changes a route.
- Defend-a-position missions with a fixed radar objective.
- Escape sequences where the player navigates a shrinking safe zone.
- Scavenging missions that trade risk against an upgrade or a restored health pip.

Each level should have an objective beyond destroying every enemy. The best
levels will use the constraints as part of their identity: a limited radar,
line-of-sight behind walls, meaningful reload timing, and the decision to keep
combat at a range where the player has time to drive, turn, and think.

# Part V — Reproducing and evaluating the work

## 19. Reading the source: before and after examples

This book accompanies the complete source code, test programs, assets, and
final game. It should therefore teach from small changes in code, not only
from diagrams and descriptions. Each technical chapter should include a
short, simplified **before** and **after** example, followed by links to the
real source files and a relevant test or on-machine observation.

The examples should be faithful to the design without reproducing an entire
function. Their job is to make the reason for a change visible in a few lines;
the accompanying source is where the reader finds the full pointer checks,
error handling, C89 declarations, and hardware details.

### Example: serial Blitter ownership versus a queued stage

**Before — correct immediate mode, but the CPU waits after every operation:**

```c
BlitLinePlane(mask, 40, x0, y0, x1, y1, 1, BLIT_LINE_NORMAL, 0);
BlitWait();
BlitAreaFill(mask, 40, &bounds);
BlitWait();
BlitMaskPen(planes, depth, 40, mask, &bounds, pen);
BlitWait();
```

**After — submit a stage, then use the Blitter's time for CPU work:**

```c
TankBlitQueueLine(&queue, &cache, mask, 40,
                  x0, y0, x1, y1, 0, 0, BLIT_FILL_SKIP_TOP);
TankBlitQueueAreaFill(&queue, mask, 40, &bounds);
TankBlitQueueStart(&queue);

prepare_scene_faces(&work);       /* 68000 work while DMA proceeds */
TankBlitQueueWait(&queue);        /* only at the real dependency */
```

The reader can then follow the real implementation in
`src/tank/tank_blit_queue.c`, `src/tank/tank_blit_irq.asm`, and
`src/tank/tank_main.c`.

### Example: per-vertex divide versus reciprocal depth

**Before — a perspective divide in the active vertex loop:**

```c
screen_x = center_x + camera_x * focal_length / camera_z;
screen_y = center_y - camera_y * focal_length / camera_z;
```

**After — a reciprocal lookup and fixed-point multiply:**

```c
scale = reciprocal[camera_z];
screen_x = center_x + shift_recip(camera_x * focal_length * scale);
screen_y = center_y - shift_recip(camera_y * focal_length * scale);
```

The full code in `src/tank/tank_fast3d.c` includes the Q19 reciprocal table,
the Q12 assembly scale table, range checks, rounding, and the fallback for
unusual depth values.

### Example: open-ended clipping versus a bounded triangle result

**Before — one general polygon can grow while meeting several clip edges:**

```c
for (each clip_edge)
    polygon = clip_polygon(polygon, clip_edge);
draw_polygon(polygon);
```

**After — every clipped unit begins as a triangle with fixed storage:**

```c
TankTri out[TANK_TRI_CLIP_MAX - 2];
TankClipTriangle(&a, &b, &c, &view, pen,
                 out, TANK_TRI_CLIP_MAX - 2, &count);
for (i = 0; i < count; ++i)
    add_scene_triangle(&work, &out[i]);
```

The reader can run the dedicated clipping test and inspect
`src/tank/tank_tri_clip.c` to see the near-plane and viewport stages in full.

### Example: a perfect pursuer versus a bounded planner

**Before — refresh player position and route every rendered frame:**

```c
enemy->aim_x = game->x;
enemy->aim_z = game->z;
route(game, enemy);
```

**After — update an aim snapshot only when its timer expires:**

```c
if (time_elapsed(&enemy->aim_delay, ENEMY_THINK_MILLISECONDS)) {
    enemy->aim_x = game->x;
    enemy->aim_z = game->z;
    enemy->aim_delay = TankAimDelay(game);
    route(game, enemy);
}
```

The full `src/tank/tank_game.c` implementation then applies continuous,
elapsed-time steering and movement between those five-Hz decisions.

### The standard chapter pattern

For every substantial optimization, the book should show:

1. The simple original code or pseudocode.
2. What it cost on the A500: CPU cycles, Chip-RAM bandwidth, Blitter waits,
   memory, or a gameplay consequence.
3. The replacement in a compact code example.
4. The full implementation file and any test program.
5. A measured or observed outcome on real hardware.
6. The remaining tradeoff.

That final item matters. A three-plane renderer has more colour but costs more
for a close object. A bounded route is cheaper but less clever. A compact
viewport frees pixel budget but reserves border space. These are the decisions
that teach the reader how to make an Amiga game, rather than merely how to
copy one.

## 20. Timing and profiling: measuring the right clock

Timing was one of the hardest parts of the project because it affected two
separate questions. The game needed a reliable elapsed interval so movement,
turning, reloads, sound, and particles meant the same thing on a five-frame-
per-second A500 and on a fast emulator. The developers also needed a reliable
measurement source to identify which frame stage was slow. An answer that was
good enough for one question was not automatically good enough for the other.

### The wrong model: frames as time

Several early versions effectively treated a rendered frame as a game tick, or
limited updates to a target rate such as 10 FPS. That makes a slow A500 appear
to have smoother control by changing the simulation, but it breaks the game
contract. A faster machine then moves tanks, shells, reloads, and enemies too
quickly, while a slow frame can make a tank travel too little in real time.

The final model records time once at the beginning of each frame, subtracts it
from the previous reading, and advances the simulation by that elapsed amount.
The renderer is free to complete as many frames as the hardware allows. A
long, expensive solid frame produces a larger next movement step; it does not
slow the game world itself.

### CIA timing, PAL, and NTSC

The game reads the free-running CIA timer-of-day field counter directly. This
avoids entering `timer.device` during an active direct-hardware game loop and
keeps the timing source close to the display refresh that is already governing
page flips. The counter is treated as a 24-bit value, and a transient backward
read during a multi-byte update is rejected instead of being mistaken for a
huge time jump.

The actual display field is sampled during startup to distinguish PAL from
NTSC. PAL ticks convert directly to 20 ms. NTSC ticks use a retained remainder
so repeated 16.666... ms intervals add up to exactly one second over time.
That same correction applies to player and enemy motion, reloads, explosions,
audio stop times, and the FPS report.

The elapsed interval is bounded after a debugger pause or disk stall. Normal
low-frame-rate play still catches up, while an accidental multi-second pause
does not throw a tank across the arena or consume every timer at once.

### Profiling had to be validated first

Early E-clock-style measurements produced impossible values and non-monotonic
samples. The figures were useful only as a warning that the measurement path
itself had become a bug. The project recorded rejected samples rather than
quietly treating them as valid frame times, then moved profiling onto the
validated field-clock domain.

Once the time source was credible, a sampled frame profile separated CPU floor
setup, CPU scene preparation, atlas setup, CPU work overlapping atlas DMA,
HUD work, floor wait, atlas wait, final wait, and whole-frame time. The
important conclusion was not a single average number. Empty-floor peaks and
close-object lows are different workloads. A mode that increases an empty
scene's peak FPS may have almost no effect on the low FPS that matters during
combat.

For player-facing diagnostics, the final game records lowest and highest FPS
from frame intervals and prints them only when exiting. It does not spend
valuable gameplay time drawing a profiler on the screen.

## 21. Fast RAM and Chip RAM are different kinds of memory

The Amiga's memory map is part of the renderer design. The 68000 can use both
Chip RAM and Fast RAM, but the custom chips can see only Chip RAM. A pointer
must therefore be chosen by the consumer, not by the convenience of the C
code that allocates it.

### Chip RAM: hardware-visible data

Chip RAM holds anything fetched or written by custom hardware:

- the front and back gameplay bitplanes;
- the off-screen polygon mask atlas;
- Copper list storage;
- raw PCM sample buffers used by Paula DMA;
- the two-plane dashboard pixels after the IFF is loaded; and
- the former stipple source, while stipple was still in use.

The display planes and atlas must be Chip RAM because the Blitter addresses
them directly. PCM must be Chip RAM because Paula reads it directly. Copper
instructions and bitplane pointers must also be hardware-visible. These are
hard constraints, not performance preferences.

### Fast RAM: CPU-owned working sets

Fast RAM holds data that only the 68000 and the Blitter interrupt handler need
to read: the main `TankWork` structure, queued Blitter jobs, face records,
sort arrays, line caches, floor caches, game state, reciprocal tables, and
precomputed yaw geometry. The large yaw cache is particularly well suited to
Fast RAM: it exchanges optional CPU-visible memory for fewer per-vertex
multiplications without consuming the fixed Chip-RAM budget.

The queue itself can be Fast RAM even though the jobs point to Chip RAM. The
interrupt routine reads register values from the queue, then the Blitter uses
the Chip-RAM pointers supplied by that job. Keeping the queue off Chip RAM
avoids competing with bitmap DMA for memory that custom hardware needs.

### Allocation decisions that saved the project

The third gameplay bitplane adds two 10,240-byte allocations in a double
buffered screen. Removing the permanent 10,240-byte stipple source made the
net Chip-RAM cost of that palette decision only one plane, or 10 KB. Raw sound
assets are also counted explicitly before startup rather than decoded into an
unknown amount of memory during play.

The dashboard BODY is loaded before display takeover into temporary storage
borrowed from the as-yet-unused queue workspace, then copied into both Chip
RAM display buffers. It does not remain as a third permanent copy. `DemoVideo`
is static rather than a large automatic structure, and the broad renderer
workspace is allocated in Fast RAM. These decisions avoid SAS/C task-stack
pressure and were part of resolving real exit-time and corruption failures.

When Fast RAM is unavailable, the game has fallbacks for data such as trig and
projection tables. The target remains a stock A500; Fast RAM improves the
working set but never changes the game rules.

## 22. Performance experiments that did not win

The final renderer is defined as much by discarded ideas as by adopted ones.
Each experiment was kept long enough to measure on the A500, then either
absorbed into the design or removed when it did not improve the relevant
workload.

### A forced frame rate

Targeting a nominal 10 FPS made the code easier to reason about briefly, but
it coupled game time to rendering and made fast machines play too quickly or
slow machines move too little. It was replaced by elapsed-time simulation.

### Individually filled floor polygons

A tile-by-tile checkerboard was visually correct and far too expensive. The
grid-line plus single-fill method replaced it. Later experiments with a radial
fan reduced line length, but left unconvincing empty corners, failed to reach
the horizon cleanly, and created alternating fill artifacts near the lower
edge. The project returned to the original projected checkerboard geometry.

### Dots and wireframe as a presumed cure

Sparse floor dots can raise the empty-scene peak FPS, and wireframe mode is a
useful performance option. Neither solved the worst combat slowdown. On the
A500, close solid objects still produced low frame rates, proving that the
critical cost was scene preparation and polygon composition rather than only
the floor or visible edge count. That evidence led to atlas packing, object
culling, stand-off combat, and CPU/Blitter overlap.

### General mathematics where game-specific mathematics works

Full three-axis transforms, all-face sorting, a general three-axis dot product,
and screen-space backface tests were examined. The tank game gains more from
yaw-only camera-space culling, cuboid face pairs, per-object ordering, and
reciprocal-Z projection. The screen-space cross product in particular happens
only after projection, too late to avoid the work this engine needed to save.

### Overly intelligent routing

A larger route graph and more frequent enemy decisions made the enemy more
expensive and less enjoyable. It behaved as an unnaturally perfect pursuer and
often forced close-range combat, which also enlarged its polygons. The fixed
corner router, aim snapshots, steering hysteresis, and standoff range made the
enemy cheaper, more readable, and more appropriate to the renderer.

### Stipple as a permanent colour solution

Two planes plus stipple preserved Chip RAM and looked period-correct, but
objects became visibly porous against the animated floor gradient. Three
opaque planes cost more for large faces, but the compact viewport and normal
combat range made the richer palette worthwhile. The project retained the
trade as a documented option rather than claiming one depth is universally
best.

### The measured experiment record

The following figures are observations from the real A500 development path,
not controlled laboratory benchmarks. Scene composition, distance to enemies,
floor mode, wall count, and bitplane depth changed between builds. Their value
is that they preserve the direction of each result and prevent a convenient
empty-scene peak from being mistaken for combat performance. A range reports
the lowest and highest frame rate observed during the stated build; an average
comes from the game's later validated frame-timing report.

| Experiment or build state | A500 observation | What it taught |
| --- | --- | --- |
| Dots instead of a grid floor | Empty scenes reached about **25 FPS**; a grid-only scene reached almost **17 FPS** | A high empty-scene number was not the target. The floor was useful for motion, and close objects still defined the playable low end. |
| Three opaque gameplay planes | Roughly **4.2–16.7 FPS** | More colour cost was real, particularly for large nearby faces, but opaque surfaces were visually stronger than the earlier two-plane stipple approach. |
| Feature-rich scene with pickups and walls | Roughly **1.6–8.3 FPS** | Added gameplay objects can dominate the budget even when their individual mesh looks small. The scene must be assessed as a whole. |
| Wedge tank and simplified scene | Roughly **2.4–12.5 FPS**, including two tanks | Fewer faces helped, but the gain was limited by shared preparation, composition, and floor work. Polygon count alone did not predict frame time. |
| Simplified walls and wider separation | About **3.3–10.0 FPS**, then **3.6–10.0 FPS** after further close-object tuning | Reducing simultaneous large objects improved the important low end more reliably than changing an isolated arithmetic routine. |
| Immutable whole-frame command list | Regressed to roughly **1.6–4.2 FPS** | Treating every tiny effect as a queued Blitter job paid interrupt and descriptor cost where a direct CPU pixel write was cheaper. It also removed useful phase overlap. The design was reverted. |
| Return to phased queueing with direct stars, dots, and explosion pixels | A later measured average of **9.9 FPS** | The practical split was coarse DMA work in queued phases and sparse, CPU-written effects during Blitter activity. “Everything on the Blitter” was not the same as “everything faster.” |
| Reduced checkerboard density | Measured average rose to about **9.75 FPS**; slowest observed frame about **3.1 FPS** | The floor is worth tuning because it is present in every frame, but it cannot remove the close-object worst case. |
| Cuboid face-table plus whole-mesh interior test | Average fell from **9.9 FPS** to **7.8 FPS** | A plausible micro-optimisation can lose when its new bookkeeping runs on every object. The experiment was reverted exactly to the prior source baseline. |
| Guarded hardware floor division | **3.1–16.7 FPS; 9.9 FPS average**, visually correct | The exact scaled `DIVS.W` path consumed no table memory and caused no regression, but it did not improve whole-frame FPS in the present pipeline. It remains as a clear target-specific implementation, not a claimed breakthrough. |

Two rules emerged from these trials. First, record the scene and metric with
every number: *25 FPS with dots and no nearby objects* is not comparable to a
combat low with two close tanks and walls. Second, a negative result is part of
the design record. Reverting the all-queued frame or the cuboid face-table
experiment was not lost work; it protected the measured baseline and made the
next hypothesis more precise.

### The optimisation ledger is part of the engineering

An optimisation should not enter the codebase as an unqualified claim that it
is “faster.” Each trial in this project belongs to a small ledger with five
entries:

1. **Hypothesis.** Name the precise cost being reduced: general long division
   in floor intersections, CPU idle time at `BlitWait()`, plane composites for
   stipple, or face work for a nearby tank.
2. **Budget.** State what the experiment may consume: Fast RAM, Chip RAM,
   Blitter jobs, interrupt time, visual fidelity, input responsiveness, or
   code complexity.
3. **Prediction.** Say which measurement should move and in which workload.
   A floor change should affect `floor CPU`; it need not improve a close-tank
   composite bottleneck.
4. **Target measurement.** Test on the A500 with a described scene, recording
   low, high, or average FPS and any visual consequence. Emulator results are
   useful for iteration, not final evidence.
5. **Decision.** Keep, revise, or revert the change, and record why. A neutral
   result may remain when it improves clarity without consuming scarce memory;
   a regression is reverted to the known baseline.

This habit makes the source companion more trustworthy. It prevents a book
from turning into a collection of folklore optimisations, and lets a reader
reproduce the reasoning even when a different game, scene, or Amiga model
produces a different result.

### Why the floor divide experiment is different

The current floor experiment is deliberately narrower than the discarded
lookup-table proposals. A full floor lookup needs heading plus independent X
and Z grid phase. At useful resolution that would consume roughly 100 KB or
more of Fast RAM, while the yaw-geometry cache already occupies about 356 KB,
the renderer workspace about 125 KB, and projection tables about 4 KB. That
does not fit responsibly alongside a 512 KB Fast-RAM target.

The replacement instead divides all floor-line coefficients by eight before
intersection. The equation remains identical, but its divisors fit signed
16-bit values. A guarded 68000 `DIVS.W` can then divide the 32-bit numerator
directly; intersections that are too far outside the viewport are saturated
and rejected or clamped exactly where the old path would not produce a visible
line. The A500 result was visually identical and frame-rate neutral:
3.1–16.7 FPS with a 9.9 FPS average. The experiment remains in the code
because it costs no table memory and makes the target-specific arithmetic
explicit, but it is not described as a measurable whole-frame win.

### Toolchain note

All portable game and renderer C follows SAS/C-friendly C89 rules. Declarations
appear at the beginning of blocks, fixed arrays have explicit bounds, and the
code avoids C99 syntax and assumptions. Assembly is built separately through
the SAS/C assembler and linked through `smake`; it is used only for small,
well-defined hot paths.

# Part VI — Building, testing, and presenting the game

## 23. Milestone builds: the visible history of the engine

The finished game makes the final renderer look inevitable. It was not. The
most useful way to present its history is as a sequence of builds that each
answered one question. Every milestone should receive one or two screenshots,
a short caption, its runnable program or tagged source state, and a note about
what still prevented it from being a game.

| Milestone | What the reader sees | What it proved | What still failed |
| --- | --- | --- | --- |
| Direct display takeover | A stable blank custom screen | Bitplane, Copper, and restore paths work | No game-world geometry |
| First Blitter line | A line in every octant | Register setup and Bresenham data are correct | CPU waits after each line |
| Wireframe cube | A rotating 3D object | Transform, yaw, projection, and input conventions work | No depth, surfaces, or world context |
| Solid cube | A filled face | Mask edges and inclusive fill work | One-polygon serial rendering is slow |
| First checkerboard | A ground plane with motion | World movement and projected floor lines are readable | Per-tile fills cost too much |
| Tank duel | A player and enemy with shells | The engine supports a basic game loop | Timing, sounds, and enemy behaviour still vary by machine |
| Copper sky and dashboard | A colourful horizon and cockpit | Raster effects and UI can coexist with the game view | The frame budget is tight |
| Queued atlas renderer | Several solid objects at practical speed | CPU and Blitter now overlap in useful stages | Close three-plane polygons remain honest bandwidth work |
| Current build | Colourful tanks, radar, sound, and levels | The engineering supports a real game rather than a benchmark | Levels and objectives need to catch up |

The milestone chapter should not hide the rough states. A photograph of a
wireframe cube on an A500, an early checkerboard with artifacts, or a
dashboard before its palette handoff is often more instructive than a polished
final image. The reader should be able to see why each next idea was necessary.

### Suggested screenshot captions

Use captions that state both what is visible and what changed underneath. For
example:

> **Figure: First filled cube.** The face is drawn as one-pixel mask edges and
> then filled by the Blitter. It demonstrates solid polygons, but each face
> still blocks the 68000 at multiple `BlitWait()` calls.

> **Figure: Packed polygon atlas.** Several faces share one mask bitmap and
> strip fills. The visible frame looks similar; the important difference is
> that the CPU can now prepare the next stage while the Blitter works.

> **Figure: Three-plane combat view.** The blue hull, red turret, green gun,
> mid-grey floor, and two-plane dashboard show the final palette split at the
> Copper boundary.

These captions make the book accessible to readers who are attracted by the
screenshots before they are ready to follow the register-level explanation.

## 24. Build the game yourself

The build is intentionally old-school. SAS/C 6.x and `smake` run on the Amiga
from the project root. The game does not require a modern cross compiler,
although a development machine is useful for editing text and preparing sound
assets.

### Required project contents

The root directory contains `smakefile`, `SCOPTIONS`, the `src`, `include`,
and `sounds` directories, `tank_dashboard.iff`, and the generated runtime
assets. The game expects these raw PCM files relative to its working directory:

```text
sounds/tank_fire.pcm
sounds/tank_hit.pcm
sounds/tank_explode.pcm
sounds/tank_engine_loop.pcm
```

The dashboard IFF is also loaded by name before the display is taken over. If
an optional visual or audio asset is absent, the program reports that fact at
startup; the code path is designed to remain debuggable rather than silently
pretend that an asset loaded.

### Build sequence

From the project root on the Amiga:

```text
smake tank tank_test tank_tri_clip_test
tank_test
tank_tri_clip_test
tank
```

`smake tank` assembles the three hand-written 68000 modules, copies their
object files to the link location expected by SAS/C, and links the final
executable. The relevant modules are `tank_fast3d_asm.asm` for the
transform/project fast path, `tank_floor_asm.asm` for guarded floor
intersection division, and `tank_blit_irq.asm` for the Blitter job dispatcher.

The CPU-only `tank_test` validates game arithmetic, floor bounds and seeds,
controls, object preparation, collision, shell blocking, delayed aiming, and
route behaviour without taking over the display. `tank_tri_clip_test` is a
separate regression program for near-plane and viewport clipping. Both tests
should pass before an on-screen failure is investigated as a renderer problem.

### First run checklist

1. Start with a PAL A500 profile if possible; the game detects NTSC but the
   PAL view provides the intended upper sky.
2. Ensure cursor keys and Space reach the Amiga keyboard rather than being
   captured by joystick emulation.
3. Confirm that the dashboard IFF and PCM files are in the runtime directory.
4. Run the game, drive briefly, fire once, toggle the floor with `F` and Tab,
   then toggle performance mode with `P`.
5. Exit with Escape or the left mouse button and confirm that Workbench returns
   with its cursor intact.

This checklist is intentionally short. It verifies display takeover, keyboard
polling, copper split, audio DMA, page flipping, floor modes, and restoration
in a few minutes.

### SAS/C note

The source remains C89-friendly: declarations start blocks, arrays have fixed
bounds, and modern language conveniences are avoided. This is part of the
experiment's discipline. A reader should be able to build the project with
the period-correct SAS/C toolchain rather than treating the A500 as a target
for code that only exists comfortably on a modern host.

## 25. The A500 laboratory: what real hardware revealed

An emulator is indispensable for rapid iteration, but it is not the final
authority. The project repeatedly reached a state where the A3000 emulator
looked smooth and correct while the A500 exposed a different failure: audio
repeated, keyboard input stopped, the display used the wrong fetch state, or a
program that ran correctly crashed only while returning to Workbench.

The practical lab method is to change one subsystem, rebuild, and run the
same short scripted check on both systems. Keep a simple notebook with the
machine profile, screen standard, asset source, current executable date, and
the exact action that caused a failure. A four-second observation such as
"press P, drive toward a wall, fire, exit" is more valuable than a memory of
"it crashed eventually."

### A diagnostic table for real-machine symptoms

| Symptom | Likely subsystem | First question to answer |
| --- | --- | --- |
| Copper sky appears but no objects respond | Blitter interrupt queue or keyboard ownership | Is the queue completing and are interrupts balanced? |
| Geometry becomes displaced or the screen freezes | Bounds, atlas, or queue lifetime | Did a job point outside its allocated bitmap or read mutable queue data? |
| Shot or explosion sound repeats | Paula channel lifetime | Is the one-shot DMA channel explicitly disabled before its hardware loop? |
| Dashboard moves or changes palette at its edge | Copper boundary or bitplane depth | Does the final playfield palette/depth change occur on the correct PAL/NTSC row? |
| AGA/1200-family display looks striped or offset | Fetch mode or stride | Has the old wider fetch state been cleared for 320-pixel, 40-byte rows? |
| Software Failure only when exiting | OS state restoration or prior memory damage | Are view, DMA, interrupts, sprites, Blitter ownership, and cursor state restored in order? |

The recurring lesson is that a direct-hardware program must be polite at both
ends. It has to claim the display and Blitter deliberately, and it has to give
them back deliberately. An A500 may tolerate less accidental state than an
emulator, which makes it a better teacher.

### The value of an observable test

The game accumulated practical test modes for a reason. Filled grid, line grid,
sparse dots, building wireframe, full performance wireframe, and the FPS
summary are not merely player options. They change a known part of the frame
cost. If dots raise the empty-scene peak but a close tank still collapses the
frame rate, the evidence points toward scene/face work rather than floor work.

Likewise, the standalone clipping test prevents an edge case from being
confused with an audio, Copper, or input problem. The book should show short
test transcripts and hardware photographs beside the relevant chapters,
because the reader learns to diagnose by changing one variable at a time.

## 26. Figures, diagrams, and companion material

The book should contain images that answer a question rather than decorate a
page. The following figure program turns the code into an approachable visual
story.

1. **A500 workbench and development setup:** the physical context and test
   machine.
2. **First Blitter line and first wireframe cube:** the minimum viable 3D
   pipeline.
3. **Solid cube mask sequence:** edges, filled mask, then destination planes.
4. **Checkerboard evolution:** per-tile fill, line grid, batched filled grid,
   dots, and the discarded radial fan.
5. **Copper raster chart:** colour changes from upper sky through horizon to
   dashboard palette/depth transition.
6. **CPU/Blitter frame timeline:** the serial `BlitWait()` baseline beside the
   interrupt-driven staged pipeline.
7. **Packed atlas diagram:** face rectangles, guard words, strip fills, and
   painter-order composition.
8. **Chip-RAM map:** bitplanes, mask, PCM, Copper, dashboard, and removed
   stipple allocation.
9. **Clipping diagram:** near-plane triangle, viewport clipping, fan output,
   and bounds checks.
10. **Hot-path decision diagram:** six-slot yaw cache, reciprocal projection,
    guarded floor division, and C fallbacks.
11. **Evidence-loop diagram:** hypothesis, A500 scene, measurement, and the
    keep/revert decision.
12. **Gameplay progression:** dashboard, radar, coloured tank components,
    cover walls, and normal stand-off combat.

The most important diagram is the CPU/Blitter timeline. It can be rendered in
the source companion as Mermaid during drafting and redrawn as a clean figure
for print:

```mermaid
sequenceDiagram
    participant CPU as 68000
    participant B as Blitter
    CPU->>B: publish clear + floor batch
    CPU->>CPU: update world; transform, cull, project, order
    B-->>CPU: floor batch completes
    CPU->>B: publish atlas edges + strip-fill batch
    CPU->>CPU: prepare composites, dashboard state, sparse effects
    B-->>CPU: atlas batch completes
    CPU->>B: publish composites + HUD batch
    B-->>CPU: final batch completes
    CPU->>CPU: swap only after destination is safe
```

The companion release should include source, tests, `smakefile`, PCM assets,
the dashboard IFF, emulator configuration notes, and tagged milestone builds.
For each printed figure, include a filename and a reproduction command or
capture procedure. That gives a reader the means to verify the claim, not only
admire the result.

# Part VII — The human story, the workshop, and the next game

## 27. Before the Amiga: the question that started the project

My original motivation in computing was games. At twelve years old I was
watching the arcade revolution happen in real time. The games were thrilling,
but a regular visit to the arcade was not something I could afford. My parents
recognised both the desire to play those games and the stronger desire to own
a personal computer and understand it. That led to the ZX Spectrum.

Spectrum BASIC became understandable quickly. Its limits became understandable
even more quickly. It was an excellent way to learn program structure, but it
could not produce the speed, animation, and screen response I associated with
the arcade games of the time. The next step was Z80 assembly language.

That learning was not a straight line. Every young assembly programmer meets
the same barriers: registers seem too small to describe a game, memory
addresses seem abstract until something must appear on the screen, a program
works in one case and fails in the next, and a change that makes one routine
faster can break the system around it. Mentorship from Pete Cooke helped me
past those barriers. It made serious graphics programming feel like a craft
that could be learned rather than a private trick used by commercial games.

For years I wrote line routines, fill routines, and sprite routines in
assembly, trying to understand state-of-the-art programming from the inside.
I made several unpublished games. They were not bad; they were unfinished.
That distinction matters. An unfinished game can still teach the author why
the finish line is difficult: the game loop must remain stable, the input must
respond, graphics must arrive on time, and every new feature competes for the
same small pool of machine time.

Then the Amiga arrived. The first graphics and audio demos were startling.
They did not merely improve on the Spectrum. They changed what seemed
possible. Multiple custom processors, bitplanes, sampled sound, scrolling,
and a display processor that could change the image during the frame made the
machine feel like a glimpse of an expensive future brought into a bedroom.

### The later answer to an early question

Later work gave me new ways to interpret that first encounter. I worked on
1990s desktop and database applications, continued graphics work because IT
applications needed 2D vector editing, built a Java 3D rendering engine for
cross-platform software, and worked with RTOS systems, display controllers,
graphics pipelines, and command pipelines. Across those systems, the
recurring concerns were familiar: ownership of memory, data layout, the cost
of a command, concurrency, timing, and knowing which processor should perform
which part of the work.

The question never disappeared: *what might I have made on an Amiga in 1987
if I had known then what I know now?*

In 2025 I bought an A500 and began answering it by building this game with
Codex. The collaboration made the experiment practical. I could articulate
the architecture, expected trade-offs, observations from hardware, and the
questions worth asking. Codex could turn those decisions into implementation,
tests, documentation, and revisions quickly enough to sustain a long sequence
of experiments. That division of work does not remove authorship from the
project. It makes the design conversation itself visible: a human specifying
what the system must mean and an AI helping make the code concrete.

### Then / now: the recurring thread

Each major section of this book should close with a small “Then / now” note.
It connects the instinct of the first home-computer generation to the mature
systems lesson without pretending that the past was technically primitive.

| Then | Now |
| --- | --- |
| “Make this routine faster.” | First reduce the work, then improve data layout, then optimise the hot loop. |
| “Draw more of the world.” | Draw only what the player can read and what the machine can sustain. |
| “Use a clever effect.” | Account for its DMA, memory, setup, and restoration costs. |
| “The game feels slow.” | Separate elapsed simulation time from the cost of drawing a frame. |
| “The demo works.” | Prove that it starts, plays, exits, restores Workbench, and behaves on the real machine. |

This is not nostalgia for difficulty. It is a record of how curiosity at
twelve became a method that still applies to a very constrained computer.

## 28. A single frame under a microscope

The most useful technical figure in the final book should be an annotated
walk through one actual frame. It gives the reader a place to connect the
separate chapters about input, game time, Blitter jobs, atlas packing, Copper,
and page flipping.

### Frame 1: establish a safe drawing surface

The display shows one gameplay bitmap while the renderer owns the other. The
new target already has the correct bitplane layout; it is not a blank concept
but a fixed Chip-RAM allocation with a known stride, depth, and playfield
window. The first queued jobs clear the game view and establish the floor.
The floor belongs at the beginning because it is background, not a polygon
competing in object painter order.

At this point the CPU should not wait simply because the Blitter has begun.
It records elapsed time, reads controls, advances player and enemy simulation,
updates sound state, and performs the yaw-only transforms needed for the
visible scene.

### Frame 2: reduce the scene before drawing it

The CPU culls objects and faces, chooses full or reduced tank geometry, and
projects only the vertices that survive. The game does not rotate arbitrary
objects in three axes because its world is a flat tank arena. It has a fixed
camera height, a fixed object-height model, and yaw. That allows precomputed
geometry, shared sine/cosine tables, reciprocal-Z projection, face-pair
culling, and screen-space work only where it earns its cost.

The key question on the annotation is not “how many polygons exist?” It is
“how many reach the atlas this frame?” A close tank can be expensive because
its surviving faces cover a large area across three planes. An off-screen tank
should be nearly absent from the drawing work.

### Frame 3: make one mask atlas do many small jobs

Surviving faces receive rectangles in the mask atlas, separated by guard
words. Their edge jobs are queued, and the Blitter draws all the one-pixel
boundaries. One inclusive-fill stage then turns those boundaries into solid
face masks. The atlas does not make the visible tank simpler; it prevents the
CPU from serialising every edge, fill, and plane composite behind a
`BlitWait()`.

While that stage runs, the CPU has time for work that does not depend on the
finished atlas: dashboard values, radar coordinates, particles, next-floor
preparation, and remaining bookkeeping. The Blitter interrupt starts the next
safe queued job. The interrupt does not decide game logic; it has the narrow,
auditable responsibility of feeding known register values into the next
Blitter operation.

### Frame 4: composite, overlay, and display

Each completed face mask is composited into only the destination planes needed
for its pen. HUD sight lines and dynamic dashboard marks are late operations,
after the opaque object planes. The Copper performs the colour and bitplane
depth hand-off between the game view and the two-plane IFF dashboard. Finally,
the display pointer flips to the completed bitmap. The old display becomes the
next drawing surface.

The printed frame diagram should place the CPU and Blitter timelines beside
the bitmap diagrams and label dependency points in red. A reader can then see
which waits are unavoidable, which are accidental, and why the queue is a
system improvement rather than a replacement for one graphics routine.

## 29. Failures that changed the design

A good technical book should not edit away the failures. They are the
evidence behind the design. This project had several classes of failure, each
with a different lesson.

### Correct image, wrong machine

Several builds looked fine on an emulated faster Amiga but behaved badly on a
stock A500: keyboard input could stop, one-shot audio could repeat, timing
could make the game unplayably fast or slow, and the frame budget disappeared
when a large tank became visible. These were not “A500 quirks.” They showed
where the program had mistaken an emulator's spare performance for a system
guarantee.

### Correct during play, failure on exit

The Workbench cursor corruption and later Software Failure on exit were among
the most valuable bugs. A direct-hardware game can render perfectly and still
be broken if it leaves the operating system's display, DMA, interrupt, sprite,
or pointer state damaged. The investigation required treating exit as a first
class rendering test, then auditing bounds and restoration order rather than
assuming the final crash originated in the final routine.

### Faster code, unstable queue

The interrupt-driven Blitter queue created a large performance gain and an
equally large opportunity for races. Early failures included a display with
only Copper and dashboard visible, geometry that jumped before crashing, and
jobs whose data changed while the interrupt still owned it. The remedy was not
to abandon the queue. It was to make queue publication, ownership, active
state, and end-of-frame completion explicit.

### Good theory, bad floor

The radial “fan” floor experiment was logical on paper: cap line length,
avoid clipping, and lower CPU cost. It produced a visual region that did not
feel like a floor, broke the checkerboard at the lower corners, and required
extra fill rules to repair parity. Reverting it was a success. A performance
idea must preserve the visual job of the feature it is optimising.

### Then / now

*Then:* a crash meant that the latest routine was probably wrong.  
*Now:* a crash is a hypothesis. Reproduce it, reduce the scene, isolate the
resource boundary, and test the ownership assumptions around it.

## 30. The decision diary: why the game looks this way

The project should preserve short dated decision notes alongside the polished
chapters. They give future readers a way to understand choices that otherwise
look arbitrary.

| Decision | Tempting alternative | Evidence | Result |
| --- | --- | --- | --- |
| Keep the floor | Remove it for raw FPS | The player lost a strong sense of turning and movement | Retain floor modes; tune its grid density and batching |
| Use two planes plus stipple | Add a third plane | Stipple saved a plane but created porous surfaces and masking work | Compact the viewport and use three opaque gameplay planes |
| Make enemy routing smarter | Search more paths more often | Better paths moved tanks too close and consumed CPU | Use sparse, bounded choices and meaningful stand-off ranges |
| Use general polygon clipping | Clip only bounded triangles | General clipping caused fragile edge cases on the target | Retain quads where safe; split and bound triangles at edges |
| Use an E-clock as universal time | Use direct elapsed system time | Samples could be non-monotonic or confused with profiling | Make elapsed wall time the game contract; profile separately |
| Draw every object at full detail | Reduce distant geometry | Distant detail did not improve play enough to justify work | Use tank-specific full and far meshes |

This diary should also contain a page of “questions we asked at the time.”
For example: *Is the CPU waiting for the Blitter?* *Does a faster A3000 change
game speed?* *Why does wireframe sometimes fail to improve the low-end frame
rate?* Each question led to a measurement or a design correction. That is the
real development narrative.

## 31. Enough Amiga hardware to understand the book

This is not a general Amiga hardware manual. It is the minimum model required
to understand the renderer.

The 68000 runs game code and prepares custom-chip registers. The Blitter is a
DMA engine suited to bitmap copies, logical combinations, line drawing, and
area fills. The Copper changes display registers at chosen raster positions;
it makes the sky gradient and the gameplay/dashboard transition possible
without a CPU loop changing colours each scanline. Paula provides the audio
DMA channels. These processors share Chip RAM, so their work overlaps but is
not free: bitplane depth, audio playback, Blitter transfers, and display fetch
all consume bus time.

Chip RAM therefore holds everything custom hardware must see: display
bitplanes, atlas and mask bitmaps, Copper lists, PCM samples, and the
dashboard image. Fast RAM holds CPU-owned tables and work structures whenever
available. The important distinction is ownership, not a simplistic rule that
all “fast” data is good. A Blitter source in Fast RAM is invisible to the
Blitter; a display bitmap in Fast RAM cannot be displayed.

The Amiga’s bitplanes are separate one-bit images. A three-plane gameplay
view does not store one eight-colour pixel byte; it stores three related
bitmaps. A pen may require one, two, or three planes to be written. That is
why palette choices become memory-bandwidth choices. The lower dashboard can
remain two planes because the Copper changes the display depth and palette at
its boundary.

The hardware chapter should include one concise diagram of this relationship:
CPU prepares queue in Fast RAM; queue describes Chip-RAM Blitter operations;
Blitter changes Chip-RAM bitplanes; Copper reads Chip-RAM list and changes
display state; Paula reads Chip-RAM samples. It teaches the reader why the
engine is a pipeline of owners rather than a collection of drawing calls.

## 32. Game design as a rendering decision

The game is a Battlezone-inspired tank duel, but its rules were shaped by the
renderer rather than added after it. This is not a compromise hidden from the
player; it is the source of a more deliberate game.

The floor is sparse enough to be affordable yet clear enough to convey yaw and
forward movement. Buildings became L-shaped walls because their job is cover,
occlusion, and a tactical landmark, not architectural simulation. Enemy tanks
choose attainable stand-off positions rather than trying to occupy point-blank
range. That gives the player time to steer, fire, and evade while also keeping
most enemy polygons smaller.

Difficulty advances through aiming delay, turning response, projectile speed,
and the number of tanks rather than silently breaking the player’s frame rate.
The dashboard turns system state into fiction: a reload delay becomes a shell-
ready lamp, movement becomes a speed needle, player health becomes gauge pips,
and enemy positions become radar contacts. The Copper view split means that
this cockpit can be stable while the upper view changes rapidly.

Future levels should continue the same rule. A maze of shootable walls is
interesting when it creates new decisions, sight lines, and temporary cover;
it is not interesting merely because it raises polygon count. Each proposed
objective should be tested with two questions: *what does the player learn to
do?* and *what does it cost in the steady-state frame?*

## 33. The source companion: how to change one thing safely

The companion code should be navigable by intent, not only by filename. The
book’s final appendix should include this map.

| I want to change… | Begin here | Then inspect |
| --- | --- | --- |
| Player speed, turning, reload, shells | `src/tank/tank_game.c` | elapsed-time conversion and dashboard scaling in `tank_main.c` |
| Enemy reaction, stand-off, aim accuracy | `src/tank/tank_game.c` | collision and wall-routing helpers, then level constants |
| Tank or shell shape and colours | `src/tank/tank_model.c` | face pens, material bitplanes, culling pairs |
| Floor density, line/dots/filled modes | `src/tank/tank_floor.c` | batching in `tank_main.c` and floor tests |
| Game viewport, horizon, palette | `src/tank/tank_main.c` | Copper/profile setup in `src/video.c` |
| Dashboard layout or active gauges | `src/tank/tank_main.c` | dashboard IFF placement and two-plane Copper boundary |
| Blitter overlap and atlas rules | `tank_blit_queue.c` | `tank_blit_irq.asm`, atlas bounds, and queue lifetime |
| Transform/projection speed | `tank_fast3d.c` | `tank_fast3d_asm.asm`, reciprocal tables, and C fallback |
| Sound effects and loop behaviour | tank audio setup in `tank_main.c` | raw PCM assets in `sounds/` |

The appendix should also establish a safe change sequence:

1. Change the smallest relevant source file.
2. Run the CPU-only test if it covers the rule.
3. Run the clipping test after touching projection, viewport, or face output.
4. Build with `smake tank`.
5. Test on an emulator for iteration, then repeat the focused test on the
   A500 before combining several changes.
6. Test exit and Workbench restoration whenever display, audio, interrupts,
   or DMA ownership changes.

The reader should never have to infer that a palette change can be a Copper
change, that a pen change can alter plane bandwidth, or that an atlas change
can affect an interrupt. The map makes those dependencies visible before they
become a difficult bug.

## 34. Retrospective: what the experiment proved

The game proved that a stock A500 can support a colourful, filled-polygon tank
game with sound, a Copper sky, a dashboard, radar, enemies, projectiles, and
hardware-correct timing when the system is designed as a pipeline. It did not
prove that every Amiga game needs the same architecture. It proved that broad
claims about what the machine “cannot do” are rarely useful until the work is
broken into memory, DMA, CPU, and game-design costs.

The largest gain did not come from a single assembly instruction. It came from
stopping the CPU from waiting for each small Blitter task, organising faces in
an atlas, reducing transforms to the yaw-only world that actually exists,
using lookup tables where repeated division had a proven cost, moving
simulation to
elapsed time, and allowing game design to reduce the most expensive cases.
The small improvements compounded because they protected the same limited
frame budget.

There are redesigns I would make from the first day of a future project:
define ownership and bounds for every DMA-visible buffer before adding effects;
write a timing and exit-restoration test harness earlier; capture milestones
as they happen; and maintain an explicit cost model for every new feature.
Those are not regrets. They are the output of the experiment.

The present game is intentionally a beginning. Future levels can introduce
objectives, shootable maze walls, different enemy roles, tactical terrain,
and a richer campaign. They should do so from a stable renderer and a clearer
understanding of the A500 than was available at the start. The original
question remains open in the best possible way: every new level is another
answer to what might have been possible, and what can still be made now.

## 35. Working diagrams for the technical chapters

The figure list in Chapter 26 describes the finished illustrations. This
chapter supplies their working diagrams. They are deliberately simple enough
to read in the Markdown source and to redraw for print without changing their
meaning. Each diagram should appear beside the chapter where its question
first becomes important, not collected only at the back of the book.

### Diagram 1: ownership of the Amiga game system

This diagram belongs in the hardware and memory chapters. It shows that the
engine is not one processor calling a graphics function. Each processor owns a
distinct kind of work, while Chip RAM is the shared physical place where
display and DMA data must live.

```mermaid
flowchart LR
    CPU[68000 CPU<br/>game, transforms, queue setup]
    FAST[Fast RAM<br/>work arrays, six-mesh yaw cache,<br/>tables, queue descriptors]
    CHIP[Chip RAM<br/>bitplanes, masks, Copper list, PCM]
    BLIT[Blitter<br/>queued lines, fills, composites]
    IRQ[Blitter interrupt<br/>advances published jobs]
    COP[Copper<br/>raster display changes]
    PAULA[Paula<br/>audio DMA]
    CLOCK[System clock + input<br/>elapsed-time simulation]
    DISPLAY[Display]
    SPEAKER[Speaker]
    CLOCK --> CPU
    CPU <--> FAST
    CPU --> CHIP
    CPU --> IRQ
    IRQ --> BLIT
    FAST --> CHIP
    BLIT <--> CHIP
    CHIP --> COP
    COP --> DISPLAY
    CHIP --> PAULA
    PAULA --> SPEAKER
```

### Diagram 2: serial renderer versus staged renderer

This is the central before-and-after diagram. It belongs beside the first
`BlitWait()` example. Empty CPU spaces in the upper track are the opportunity
the project recovered; the lower track shows that the queue does not eliminate
dependencies, but moves unrelated CPU work into the Blitter's active time.

```mermaid
sequenceDiagram
    participant C as 68000: serial baseline
    participant B as Blitter
    C->>B: draw one edge
    C->>C: BlitWait
    C->>B: draw next edge
    C->>C: BlitWait
    C->>B: fill one face
    C->>C: BlitWait
    C->>B: composite one face
    C->>C: BlitWait
```

```mermaid
sequenceDiagram
    participant C as 68000: staged pipeline
    participant I as Blitter interrupt
    participant B as Blitter
    C->>I: publish immutable clear + floor batch
    I->>B: start next job when Blitter finishes
    C->>C: update game, transform, cull, project, order
    C->>I: publish atlas edges + strip-fill batch when inputs are ready
    C->>C: prepare composites, HUD values, sparse CPU effects
    I->>B: advances only published jobs
    C->>I: publish composites + final HUD batch
    C->>C: wait only at true page-flip dependency
```

### Diagram 3: packed mask-atlas strip

This belongs next to the atlas discussion. Guard columns protect fill and
word-aligned Blitter operations from one polygon affecting its neighbour. The
visible faces are later composited to the destination planes in painter order.

```mermaid
flowchart LR
    EDGE[Visible face edges] --> ATLAS[Packed mask atlas]
    ATLAS --> A[Face A<br/>edge then fill]
    A --> GA[Guard word]
    GA --> B[Face B<br/>edge then fill]
    B --> GB[Guard word]
    GB --> C[Face C<br/>edge then fill]
    C --> GC[Guard word]
    GC --> FILL[One or more strip fills]
    FILL --> COMP[Painter-ordered composites<br/>to gameplay planes]
```

### Diagram 4: Copper-controlled screen split

This shows that the dashboard is not merely drawn below the game. The Copper
changes display interpretation at the split: palette and bitplane depth become
dashboard values while the game renderer uses its three-plane view above.

```mermaid
flowchart TD
    SKY[Upper playfield<br/>sky and horizon Copper colours] --> GAME[Three-plane gameplay rows<br/>pens 0 to 7]
    GAME --> WAIT[Copper WAIT at the measured playfield boundary]
    WAIT --> DASH[Two-plane dashboard rows<br/>grey palette and IFF background]
    DASH --> END[End of display window]
```

### Diagram 5: bounded triangle clipping

The clipping diagram makes the safety rule visual: inexpensive yaw culling
rejects hidden faces first, submitted faces are triangulated to give clipping
a fixed input, and only a triangle crossing a boundary reaches the bounded
clipper.

```mermaid
flowchart LR
    Q[Candidate face] --> C{Yaw-only pair selection<br/>and backface cull}
    C -- hidden --> X[Discard before projection]
    C -- visible --> T[Triangulate face]
    T --> S{Touches near plane<br/>or viewport edge?}
    S -- no --> D[Project and submit normal triangle]
    S -- yes --> N[Clip against near plane<br/>bounded vertex list]
    N --> V[Clip against viewport<br/>bounded vertex list]
    V --> F[Triangulate result<br/>submit safe faces]
```

### Diagram 6: time, simulation, and frame rate

This separates the clock that moves the world from the variable amount of time
needed to render a frame. It explains why a 5 FPS A500 and a fast emulator
should have different smoothness but comparable tank speeds, reloads,
projectiles, and enemy decisions.

```mermaid
flowchart LR
    CLOCK[Read elapsed system time] --> DELTA[Clamp and convert to milliseconds]
    DELTA --> SIM[Player, enemy, shells,<br/>reloads, explosions, sound]
    SIM --> RENDER[Render current state<br/>at whatever FPS hardware permits]
    RENDER --> CLOCK
    RENDER -. frame duration is measured,<br/>not used as game speed .-> FPS[FPS summary]
```

### Diagram 7: modern WAV library to Paula playback

This makes the contemporary workflow concrete. Modern tools improve asset
preparation; they do not make the Amiga perform modern audio decoding.

```mermaid
flowchart LR
    WAV[WAV source library] --> CHOOSE[Audition and choose<br/>gameplay role]
    CHOOSE --> CODEX[Codex conversion request<br/>trim, mono, resample, level]
    CODEX --> PCM[Signed 8-bit mono<br/>even-byte raw PCM]
    PCM --> TEST[Audition on A500]
    TEST --> CHIP[Load into Chip RAM]
    CHIP --> PAULA[Paula DMA channel]
    PAULA --> GAME[Loop or timed one-shot<br/>under elapsed-time control]
```

### Diagram 8: feature evaluation is a design loop

This diagram is reusable whenever a future level feature is proposed. It
keeps performance from becoming a late implementation concern by evaluating
player value, visible cost, system cost, and testability together.

```mermaid
flowchart TD
    IDEA[New game or visual idea] --> PLAY{Does it create a<br/>player decision?}
    PLAY -- no --> DROP[Discard or simplify]
    PLAY -- yes --> COST[Estimate CPU, Blitter,<br/>Chip RAM, DMA, art cost]
    COST --> HYPOTHESIS[State the precise hypothesis<br/>and predicted affected metric]
    HYPOTHESIS --> TEST[Build a focused test mode]
    TEST --> A500[Test the stated scene on real A500]
    A500 --> MEASURE[Record FPS range or average,<br/>profile phase, and visual result]
    MEASURE --> RESULT{Improves play within<br/>the frame budget?}
    RESULT -- no --> REVISE[Reduce, batch, simplify,<br/>or change the game rule]
    REVISE --> COST
    RESULT -- yes --> KEEP[Keep and document<br/>evidence and trade-off]
```

For the printed edition, each Mermaid source diagram should be
redrawn in one high-contrast visual language: Bitplane/Chip-RAM operations in
one colour, CPU/Fast-RAM operations in another, and timing dependencies
visibly marked. The source diagrams remain valuable in the companion
repository because readers can inspect, amend, and regenerate them alongside
the code.

### Diagram 9: frame execution and Blitter batching contract

This is the diagram for the renderer itself. It makes the order of execution
and its dependency boundaries explicit: broad background work starts first,
the CPU performs scene preparation while it runs, atlas drawing and filling
are grouped into a second batch, then final composites and HUD work form the
last batch before the only unavoidable page-flip wait. A box can move to a
different stage only when its inputs are ready and it does not overwrite data
still owned by the Blitter.

```mermaid
flowchart TD
    A[Begin back-buffer frame] --> B[Publish batch 1:<br/>clear playfield + floor]
    B --> C[Blitter owns batch 1]
    B --> D[68000 owns parallel work:<br/>elapsed-time simulation, input,<br/>enemy decision, yaw transform,<br/>cull, project, order]
    C --> E{Batch 1 complete?}
    D --> F[Prepare atlas rectangles,<br/>edge descriptors, fill bounds]
    E --> G[Publish batch 2:<br/>atlas edges + strip fills]
    F --> G
    G --> H[Blitter owns atlas mask]
    G --> I[68000 owns parallel work:<br/>radar values, dashboard state,<br/>particles, next-frame floor data]
    H --> J{Atlas complete?}
    I --> K[Prepare final face composites<br/>and HUD descriptors]
    J --> L[Publish batch 3:<br/>face composites + HUD]
    K --> L
    L --> M[Blitter owns final destination planes]
    M --> N{Final batch complete?}
    N --> O[Swap display and back buffers]
    O --> A
```

The accompanying caption should distinguish **batch submission** from
**batch completion**. Submission is fast CPU work that gives ownership of a
known list to the interrupt dispatcher. Completion is a true dependency: the
CPU must not flip the page, reuse an atlas region, or alter a queue entry until
the Blitter has finished with it. This is the core of the CPU/Blitter time
split, and the diagram should recur in the pipeline, profiling, and
reliability chapters.

### Diagram 10: hot-path lookup and fallback decisions

This figure links the table catalogue to the code path. It prevents a reader
from thinking that every calculation is a lookup or that assembly is entered
without range checks. The normal, bounded case uses Fast-RAM data; unusual
depths and allocation failures take an explicit correct C path.

```mermaid
flowchart TD
    MESH[Mesh vertex and yaw] --> CACHE{Six-slot yaw cache<br/>available?}
    CACHE -- yes --> YAWED[Read cached yawed X/Z]
    CACHE -- no --> ROTATE[C yaw-only fixed-point rotation]
    DEPTH{Depth in assembly<br/>table range?}
    YAWED --> DEPTH
    ROTATE --> DEPTH
    DEPTH -- yes --> RECIP[Read reciprocal / Q12 scale table]
    RECIP --> PROJECT[Assembly project and rounded shifts]
    DEPTH -- no --> SAFE[C projection and near-plane handling]
    SAFE --> CLIP[Triangle clipping if needed]
    PROJECT --> SUBMIT[Submit visible face]
    CLIP --> SUBMIT
    FLOOR[Floor intersection] --> SCALE[Scale coefficients by 1/8]
    SCALE --> DIV{Safe signed<br/>DIVS.W range?}
    DIV -- yes --> HW[Guarded TankFloorDiv32By16]
    DIV -- no --> CLAMP[Clamp or reject invisible line]
    HW --> GRID[Floor line or fill seed]
    CLAMP --> GRID
```

### Diagram 11: a measured performance claim

This figure is the evidence contract used throughout the experiment record.
It distinguishes a local microbenchmark from a game result and makes a neutral
or negative finding useful rather than embarrassing.

```mermaid
flowchart LR
    CHANGE[One isolated change] --> SCENE[State A500 scene:<br/>floor, wall count, distances, planes]
    SCENE --> METRIC[Choose metric:<br/>phase time, FPS range, average, visual result]
    METRIC --> RUN[Test on real A500]
    RUN --> COMPARE{Compare with the<br/>known baseline}
    COMPARE -- regression --> REVERT[Revert exactly and record why]
    COMPARE -- neutral --> KEEP2[Keep only if clarity or memory<br/>budget justifies it]
    COMPARE -- relevant win --> ADOPT[Adopt with stated trade-off]
    REVERT --> RECORD[Add result to experiment ledger]
    KEEP2 --> RECORD
    ADOPT --> RECORD
```

## Source map

The primary implementation files are:

- `src/tank/tank_main.c` — game loop, scene submission, palette, dashboard,
  floor batching, and frame orchestration.
- `src/tank/tank_blit_queue.c` and `tank_blit_irq.asm` — asynchronous Blitter
  job queue and interrupt dispatcher.
- `src/tank/tank_fast3d.c` and `tank_fast3d_asm.asm` — Fast-RAM tables,
  cached yaw geometry, and assembly projection paths.
- `src/tank/tank_floor.c` and `tank_floor_asm.asm` — projected grid
  boundaries, filled checkerboard seed generation, and guarded hardware
  division for bounded floor intersections.
- `src/tank/tank_game.c` — time-based player/enemy simulation and combat.
- `src/tank/tank_model.c` — tank, shell, and wall meshes and material pens.
- `src/video.c` — display takeover, Copper setup, palette boundaries, double
  buffering, PAL/NTSC display profile handling, and clean restoration.

## Editorial direction

This document is the technical spine of a future book. Each chapter should add
a short first-person section: what was observed on real hardware, which
plausible idea failed, why the debugging evidence changed the next design, and
how the final result felt when it first ran correctly on an A500. It should
also include the concise before/after code pattern defined above, followed by
the exact implementation and test files. Those decisions are the human story
behind the code.
