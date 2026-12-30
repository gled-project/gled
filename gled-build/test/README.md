# Gled tests

Checks to run against a built gled tree. A clean build proves very little:
dictionaries can go stale silently, and the worst bug found so far passed the
build and the class checksums while corrupting the heap. Run, in this order:

1. `make` — clean.
2. After a change to `gled_mk_dict_gen.pl` or `gled_mk_dict_dep.pl`,
   regenerate the dictionaries (remove `libsets/*/dict/*`,
   `libsets/*/make_dict.inc` and `libsets/*/lib/*.pcm`) and rebuild. Make
   regenerates a libset's dictionary and C++ module when a gled header it
   includes, a `LinkDef.h`, `glass.list`, ROOT's `modules.idx` or the
   module of a libset it requires changes, but it does not track the
   generators.
3. `regress/` — dictionary selection and class checksums.
4. `demos/run_demos.sh` — the demos, including how they shut down.
5. `cluster/run_cluster.py` — when MIR routing, Saturn or queen code changed.
6. `signals/` — when signal handling, start-up or shutdown changed.
7. `auth/run_auth.sh` — when authentication or `GKeyRSA` changed.

Everything needs the gled environment (`source build_env.sh`, which sets
`GLEDSYS`). Tests that start `gled` open windows and need `DISPLAY`; an
off-screen X server keeps them off the desktop:

```sh
Xvnc :77 -geometry 1600x1200 -SecurityTypes None &   # once
export DISPLAY=:77
```

`timeout N gled ...` exiting with 124 means gled ran until timeout's SIGTERM
and then exited. That is not enough on its own: timeout also returns 124 when
gled aborts while shutting down after the SIGTERM. Check the output too
(`run_demos.sh` does), and `coredumpctl list`.

A test can also end by itself. A macro returns when it has set up its
timers, so it has to tell gled when its work is done:

- `Gled::AddCoreTask(name)` when it starts work that goes on after the macro
  has returned;
- `Gled::CoreTaskFinished(name, status)` when that work is done. The status
  is Unix style, 0 for success.

Each call prints one message with the name and the number of open core
tasks. A finish without a start makes the number negative, which shows a
mismatch.

Three options make gled act on it:

- `--auto-exit`: gled exits when all core tasks have finished. Its exit
  status is that of the first task that failed, else 0. If no macro starts a
  core task, gled keeps running. `Gled::EnableAutoExit()` does the same from
  a macro.
- `--auto-exit-ttl-min <s>`: gled does not exit before `<s>` seconds. It
  implies `--auto-exit`. A run without core tasks exits at `<s>`.
- `--auto-exit-ttl-max <s>`: gled exits after `<s>` seconds at the latest,
  also when core tasks are still running; the exit status is then 124. It
  can be used without `--auto-exit`.

Both times count from the moment the command-line macros have returned.
`<s>` is in seconds: `20`, `2.5` or `20s`. A script whose stdin is not a
terminal needs `--noprompt` as well. The messages go to Gled's log, which
`--log +` sends to stdout:

```sh
cd $GLEDSYS/demos/GledCore
gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_renderables.C; echo $?
gled --noprompt --auto-exit-ttl-max 5 hello_gled.C
```

## regress/

**`dictsig.pl`** prints, from the generated rootcling sources, every
`TGenericClassInfo` (name, version expression, `Set*` calls), the
`classesHeaders` names and the `AddClassAlternate` calls, sorted. The
dictionaries are C++ modules, which leave `classesHeaders` empty. Diff it
against the baseline to show that a change kept the dictionary selection:

```sh
perl regress/dictsig.pl $GLEDSYS/../libsets/{GledCore,Numerica,Audio1,Geom1,GledGTS,Var1}/dict/*_Dict.cc \
  | diff regress/dictsig.baseline -
```

The baseline covers the six base libsets (436 lines, 2026-12-29).

**`ckdump.C`** writes the class version and checksum of the 151 glasses of
the six base libsets to `CKDUMP.txt` in the current directory:

```sh
cd <scratch dir>
gled --run --rnr GL --noprompt $GLEDSYS/test/regress/ckdump.C
diff $GLEDSYS/test/regress/cksum.baseline CKDUMP.txt
```

Checksums cover persistent members only. A transient (`//!`) member can appear
or vanish, shifting every offset behind it, without moving a checksum — so
checksums plus demos, never checksums alone. When a change legitimately alters
a class, copy `CKDUMP.txt` over `cksum.baseline` after the demos pass, and say
why in the ChangeLog.

**`deptest.C`** asserts `Var1`, which has the deepest dependency chain, and
reports per libset whether the base, `_View` and `_Rnr_GL` init symbols
resolve. All six should say `yes yes yes`:

```sh
gled --run --rnr GL --noprompt $GLEDSYS/test/regress/deptest.C
```

**`noassert.C`** checks in a Geom1 and a Var1 lens without `AssertLibSet`
and spawns an Eye. The rootmaps load the libraries; `ZQueen::CheckIn` must
set up the libsets. The six libsets should say `yes yes yes` (`yes no no`
under `saturn`, which loads no View or renderer libraries), and `gled` must
keep running until the timeout:

```sh
cd $GLEDSYS/demos/GledCore
timeout 22 gled --rnr GL --noprompt $GLEDSYS/test/regress/noassert.C
timeout 22 saturn --noprompt $GLEDSYS/test/regress/noassert.C < /dev/null
```

**`rnr_deps.C`** links one Text from two ZNodeLinks, then, through delayed
MIRs, gives the Text a font, adds a child to it, removes the child and unlinks
one ZNodeLink. With `GLED_RNR_VALIDATION=1` the render driver reassembles every
program each frame and compares it with the cached one, printing `stale
program` for each invalidation still missing two frames later; a lens can
change under a render before its ray arrives. `GLED_RNR_TRACE=<prefix>`
writes each distinct frame, the lenses and calls in order, to
`<prefix>.<driver>.trace`. A `GLED_RNR_` switch that is on or off is off
when set to `0` or to nothing, and on when set to anything else:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 GLED_RNR_TRACE=/tmp/deps timeout 22 gled --noprompt $GLEDSYS/test/regress/rnr_deps.C
```

There must be no `stale program` line, and the trace must hold a frame with
the font's pre and post calls around the Text's draw under each link.
The programs are built from the render rules of the libsets,
`Rnr/<Renderer>/rules`, which the renderer libraries embed when they are
built.

Validation (`GLED_RNR_VALIDATION`), the draw census (`GLED_RNR_CENSUS`) and
the state-change statistics (`GLED_RNR_STATE_STATS`) are the render
instruments. A tree configured with `--no-rnrinstruments` is built without
them, and their switches then do nothing. `rnr_frame.C`, `rnr_transparent.C`
and `rnr_census.C` check the census's counts, so they need the instruments.
After a change of the option, run `make clean` before `make`.

The Tracy profiler's client (github.com/wolfpld/tracy) is built in with
`--tracy=<Tracy's source directory>`. It records only while a capture is
connected and listens on localhost only. With the macros of
`RnrBase/RnrProfile.h`, gled marks the end of each headset frame and puts zones
on the frame's steps, on `Pupil::Render`, on the picks and on the render's end.
To capture 30 s and export the zones, use `tracy-capture` and
`tracy-csvexport` built from the client's release:

```sh
tracy-capture -o frames.tracy -a 127.0.0.1 -s 30
tracy-csvexport -u frames.tracy > zones.csv
```

After a change of the option, run `make clean` before `make`.

The render record writes what a pupil's renders cost, frame by frame, into an
RNTuple. Its writer is built in with configure's `--rnr-record`. The writer
uses libROOTNTuple, so libGledCore_Pupils then depends on it. Without the
option, setting the record's file prints once that the build has no render
record. After a change of the option, run `make clean` before `make`.

`PupilInfo`'s `RnrRecordFile` names the record's file; empty is off, and a new
name recreates the file. While it is set, the pupil writes an entry per frame,
a draw outside a headset session or a headset frame, with every render made
since the previous entry except the fake overlay's, which the GL driver does
not count. A render has its kind (window, eye, panel, pick or queue pick), the CPU time of
each phase, the GPU time of each from timestamp queries, the lenses walked and
culled, the render queue's counts, the fallbacks by reason, the time waited on
the uniform ring and a pick's readback. The phases are the GL driver's
`BeginRender`, the scene up to `FlushTransparent`, `FlushTransparent`, the
overlay up to `EndRender`, and `EndRender`. `FlushTransparent` flushes the last
opaque batch and then draws the transparent parts. The driver's
`RnrRecord::Scribe` takes the renders down and hands the frames to the writer.
The structs are `RnrRecord::Frame`, `Render` and `GL` in `Stones/RnrRecord.h`.
A pick from the render queue (`GLQueuePick`) has no `BeginRender`: its scene
phase is its ask, which runs the ID pass and finds each drawn item's node, and
it walks no lenses. Its `fWalked` holds the queue's items that the ID pass
could draw, and `fCulled` those that the pick's volume culled.
A pick made between two draws belongs to the second draw's frame. The file is
complete when it is closed: when the name is emptied, when gled exits, also
after `timeout`'s SIGTERM, and when the pupil goes away. A pupil that goes away
leaves its last few frames without their GPU times.

When the headset's images cannot be drawn into, as with Mesa's llvmpipe against
Monado on lavapipe, `PupilXr` renders the left eye for the window alone, and
under `XrWindowSource` Own or None no eye at all. Render times from such runs
under those sources are not comparable with runs under Eye.

**`rnr_record.C`** draws a still scene with the record on for 13 redraws and a
pick, then empties `RnrRecordFile` and reads the file back. The frames must be
in order, one per redraw, each with one window render; the pick, served after a
draw's frame ended, must be in the next frame, before its window render; the
renderables and instanced draws must sum to what the GL drivers counted; each
render's phases must end before the next render starts or its frame ends, and
the window render must start inside its frame; and every render must have its
GPU times. The macro's argument is the file, `rnr_record.root` in the temporary
directory by default. The macro needs a build with `--rnr-record` and must
print `rnr_record: all passed`:

```sh
cd $GLEDSYS/demos/GledCore
gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_record.C
```

**`rnr_record_sum.C`**, in `test/`, prints a record's numbers: the frames and
the intervals between their starts, the renders per kind, each phase's CPU and
GPU time at the median and the 99th percentile, and the counts per render; for
the picks from the render queue also the items per ask that the ID pass could
draw, culled and drew:

```sh
root -l -b -q "$GLEDSYS/test/rnr_record_sum.C(\"/tmp/rnr_record.root\")"
```

A headset frame also has a headset part, `RnrRecord::Headset`. The part holds
OpenXR's predicted display time and period and whether the frame should render;
the record's times at the start of the wait for the frame and at the ends of
the frame's steps (the wait, reading the input, the intentios, the panel, the
eyes, handing the frame over and the work after it); the rig's metres per unit;
the CPU time and the bytes of the frame's collects of picks from the render
queue (`fCollectTime`, `fCollectBytes`);
the frame's three `Datum`s, of the hands and the head; the panel's frame and
whether it was shown; and an `RnrRecord::Held` for each held node. A `Held` has
the node's ID and hand, whether it is held on the laser, the transform the hold
last set (`Impressio::Hand::fHeldLocal`), whether the hold sent that transform
in this frame (`bHeldSent`), and the transform each eye drew the node with.
ZNode's GL renderer hands the scribe the transform it draws a node with. For
the nodes that `PupilXr` watches, the held ones, the scribe keeps the transform
from each eye render. The frame keeps its headset part in a vector, which is
empty in a desktop frame.

**`rnr_record_held.C`**, in `test/`, prints how the held nodes follow the hands.
It counts the missed displays, as steps of the predicted display time over 1.5
periods. A kink is the distance of a grip position from the point between its
neighbours at its time. For each hand, the macro counts the kinks over 1 mm and
over 2 mm, also per second of motion, while the hand moves faster than 2 cm/s;
a kink over 20 mm counts as a jump. For each held node and eye, in the frames
with a send, it gives the lag in frames, how often the lag changes, and which
eye is behind when the eyes differ. The lag is the smallest j for which the
drawn transform equals the one sent j sends before. The macro also gives the
drawn error, the distance between the drawn and the sent position, at the
median, the 95th percentile and the maximum, in mm and in percent of the step
between the last two sends. The error in mm goes through the rig's metres per
unit and assumes a parent not scaled against the world. The macro first checks
its inputs: a display time in every headset frame, rigid sent transforms, and a
drawn transform for every eye that rendered. When the headset's images cannot
be drawn into, the right eye does not render and gets no numbers:

```sh
root -l -b -q "$GLEDSYS/test/rnr_record_held.C(\"record.root\")"
```

Each pre op of a program is paired with the next post op of the same renderer.
Validation prints `unpaired pre` or `unpaired post` when one has no partner;
such a program is never culled. A renderer reached again inside its own
subtree is not entered again, and `RnrDriver::Render cycle at` is printed once
for it. **`rnr_cycle.C`** links a sphere's child back to the sphere. It must
print the cycle line once and run until the timeout:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 timeout 22 gled --noprompt $GLEDSYS/test/regress/rnr_cycle.C
```

Blended renderables (below), those under a `ZGlBlending` with blending on
and an `RnrAlgo` of `RA_Sorted` or `RA_Ordered`, are listed at the traversal
and drawn after the rest of the scene, back to front or in tree order;
`RA_InPlace`, the default, `GLED_RNR_TRANSPARENT=0` and draws the old way
are drawn in place (`docs/glasses.md`). The traversal lists a blended part
with its op's sort point, and the key of its pipeline state has depth writes
off unless a blending in scope sets them; the flush leaves it, and
`FlushTransparent` draws the parts from their render states and pipeline
states, adjacent equal ones as one instanced draw. **`rnr_transparent.C`**
draws as renderables: two overlapping spheres of alpha 0.5, the near one
first in the tree, under each `RnrAlgo` and the old way, and checks the
colour of the overlap; the far one sorted and the near one in order, which
is drawn first; four spheres along the view in two branches at interleaved
depths, against the same spheres put in order by hand; two spheres around
one centre, whose tie the tree order decides; a marker above a puff, whose
sphere, wall and ring sort by the marker's one point although the wall and
the ring lie below the puff; a board on a flat and a smooth path in one
render, against two boards; and an `Amphitheatre`'s lines of no width of
their own under a blending of line width 4, sorted and in place. It counts
the parts listed for the transparent pass per render through the census. One
run cannot turn the pass off, so the macro reads `GLED_RNR_TRANSPARENT` and
expects every draw in place when it is 0. Validation reports a mesh that
changed between its submit and its draw, also in the transparent pass.

```sh
cd $GLEDSYS/demos/Geom1
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_transparent.C
GLED_RNR_TRANSPARENT=0 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_transparent.C
```

The proofs below that compare the two ways leave out the scenes with a
sorted or an ordered blending, where the old way draws in place:
`rnr_renderables.C`'s blended scene, `rnr_box.C`'s blended, `rnr_geo.C`'s alpha,
seethrough and seethrough_pair, `rnr_marker.C`'s sorted and
`rnr_smorph.C`'s kinds.

Lenses whose renderer gives a box (so far Extendio, in `tringula.C`) are culled
against the view frustum; `GLED_RNR_CULL=0` turns that off. Validation also
reports a GL modelview that differs from the driver's position stack at a cull
test, and a culled box whose corners are not all outside one clip plane.

The terrain of `tringula.C(mode, faces_per_patch)` is split into patches of
about that many triangles (default 512, 0 for none). Patches are culled by
their box and, while GL culls back faces, by their normal cone; validation
confirms each cone cull triangle by triangle. Smooth and flat shading draw from
vertex buffers; `GLED_RNR_VBO=0` turns them off. Validation confirms the flat
buffers when they are built and reports GL errors after each render.
`GLED_RNR_STATS=<n>` prints the
mean and maximum render time and the culled lenses and parts every n renders,
the renderables listed for the transparent pass and its CPU time, and
when renderables were drawn, their draws, binds and uploads per render.
It calls `glFinish`, so measure with vsync off (`__GL_SYNC_TO_VBLANK=0` on
NVIDIA). The terrain draws flat by default; `regress/tringula_shading.C`, run
after it, switches to smooth shading, and with `strips=1` to triangle strips:

```sh
cd $GLEDSYS/demos/Var1
GLED_RNR_VALIDATION=1 timeout 22 gled --noprompt 'tringula.C(2,300)' \
  "$GLEDSYS/test/regress/tringula_shading.C(1,1)"
```

Validation also compares each read of a mod during a call of a program with
the `uses` rules of the glass whose renderer runs the op
(`docs/render-rules.md`) and prints
`RnrDriver undeclared mod read: <Mod> by <Glass> '<lens>'[<id>]` once per
pair of classes. When a driver is deleted, or at exit for one still alive
(pupils' drivers are not deleted), it prints the reads it counted, one line
per reader, mod class, source and the glass whose call set the default:

```
RnrDriver mod-read Text ZRlFont render-default PupilInfo 637
```

The source is `scoped` (the top of the mod's stack, pushed by a `PreDraw`),
`render-default` (a default set earlier in the same render, by the `Draw` of a
mod or by the pupil), `leaked-default` (a default set in an earlier render) or
`autogen` (the default lens the driver makes when nothing set one). A `-`
stands for a read outside the calls of a program, or for a default set
outside them, as the pupil does before the overlay. In the last column `-`
also stands for `scoped` and `autogen`, which have no setter.

Validation also checks the mods of the classes that `backend.uses` names
(`docs/render-rules.md`): `ZGlBlending`, `ZGlLightModel` and `ZGlMaterial`
for GL. The driver keeps one state stack of lenses per class, in every mode:
a mod's `PreDraw` pushes a copy of the top with the mod's non-`Nop` groups
applied to it, its `PostDraw` pops it and sets GL from the new top, and its
`Draw`, unscoped, applies the mod to the top. The bottom is read from GL at
the start of each render. Before and after each draw, and after each call of
those mods, validation compares the tops with GL, and prints a difference
once per mod class, group, place (`at`, `pre`, `draw`, `post`), glass and
member:

```
RnrDriver stack ZGlLightModel.ShadeModel differs from GL at Box 'Brick Box'[312]: ShadeModel stack 0x1d01 GL 0x1d00
RnrDriver stack ZGlLightModel.ShadeModel differs from GL after RectTerrain 'Terrain'[298] draw: ShadeModel stack 0x1d01 GL 0x1d00
```

`at` gives the state a draw is made under. `after <Glass> '<lens>'[<id>] <call>`
gives a difference the call made: a draw, or a mod's `pre`, `draw` or `post`.
`RnrDriver stack bottom differs from the first render's` gives what earlier
renders left in GL. At exit each driver prints the counts, one line per
difference, as `RnrDriver state-diff <Mod>.<group> <at|pre|draw|post|bottom>
<Glass> <member> <count>`, and the calls of the mods, by where they came from,
the depth of their stack and the number of other classes in a scope, as
`RnrDriver state-call <Mod> <push|draw|pop> via <op|Glass> ...`.
Before and after each draw validation also compares GL's lights and clip
planes with the driver's tables of the lamps and clip planes that are on, and
prints a difference once per light or plane, place, glass and member, as
`RnrDriver lamp table differs from GL at <Glass> '<lens>'[<id>]: GL_LIGHT<n>
<member> table <values> GL <values>` and `RnrDriver clip table differs from
GL ...: GL_CLIP_PLANE<n> ...`; the counts at exit name them `lamp.GL_LIGHT<n>`
and `clip.GL_CLIP_PLANE<n>`.
In every mode the driver also warns once about a state stack left unbalanced
(`state stack of <Mod> ...`), and about a class that `backend.uses` names
without a `GLStateRegistration`, or the reverse. `run_demos.sh` fails on
`differs from GL`, on `state stack of` and on `GLStateRegistration`; the bottom
lines are a measurement of what unscoped mods leave across renders and do
not fail it. Picking is not checked. **`rnr_state.C`** draws spheres under
nested, listed and unscoped mods of the three classes, a front-and-back
material inside a front-only one under two-sided lighting, and two blended
ones, and turns one of its scopes so that it renders until killed:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 timeout 22 gled --noprompt $GLEDSYS/test/regress/rnr_state.C
```

`run_demos.sh` counts validation's reports as failures, so
`GLED_RNR_VALIDATION=1 demos/run_demos.sh <outdir>` checks the render
programs, the mod reads, the state stacks of the GL-state mods and the
culling of every demo it runs. With `GLED_RNR_RENDERABLES=0`,
`run_demos.sh` runs the demos the old way.

`GLED_RNR_STATE_STATS=<n>` measures how often the GL state of the draws
changes, for a render vector that would sort the draws by state. The GL
driver gives each draw a render state, equal for two draws of a render
exactly when the lenses on top of the state stacks have equal content and
the lamps and clip planes that are on are equal, as the driver's tables hold
them when one is turned on or off. A lamp turned on again in another scope is
the same lamp.
A `GL_PRIMITIVES_GENERATED` query around each draw of a renderer
that is not a mod, and around the parts of each draw in the transparent
pass, tells whether the draw emitted anything. Every n renders the driver
prints, per render, the draw ops, the draws that emitted primitives, the
primitives, the render state changes between consecutive emitting draws and
the distinct render states among them, the same two for the pair of render
state and glass class, the runs of emitting draws with an equal pair and the
longest run; then the render state changes and render states with the lamps
and clip planes taken by renderer; and the emitting draws, render state
changes and render states of the draws in place only, since the transparent
pass keeps its depth order. At exit it prints the ten render states with the
most emitting draws in the last render it measured, with the mod that pushed
the top of each state stack (`bottom` for none), the number of lamps and
clip planes on, and in brackets the number of each part of the render state,
which differs also where an unscoped mod changed an entry. The queries slow
the render, hence a variable of its own; picking renders and display-list
compiles are not measured:

```sh
cd $GLEDSYS/demos/Var1
GLED_RNR_STATE_STATS=20 gled --noprompt --auto-exit-ttl-max 40 tringula.C
```

**`shader_rnr_speed.C(n, lod, secs, away)`** times `n` spheres of the given
LOD, drawn the old way by `gluSphere` and then as renderables of the GL
driver, below, for `secs` seconds each. It is not a pass or fail test. The spheres form a cube when `n` is the cube of 10 or
more, otherwise a square, and the demo queen is made large enough for them.
With `away` true the camera looks away from them: `Sphere` gives the driver
no cull box, so every sphere is still traversed, drawn and clipped, but none
is rasterised, and the difference from the run in view is the rasterising.
The macro prints how long building the scene took, a line at each switch,
and the resident memory of the process at both, and it sets
`GLED_RNR_STATS`, unless it is set, so that the GL driver prints its mean
render time every 100 renders, or every 10 from 5000 spheres. Compare the
means between the switch lines and leave out the first after each switch,
which mixes two paths. `secs` defaults to 8 and one more per thousand
spheres, and must allow a few stats lines per path. Under `--auto-exit` the
macro ends after the last path. On llvmpipe a render of 32768 spheres takes
5 to 17 s: there set `GLED_RNR_STATS=1` and pass 100 as `secs`:

```sh
cd $GLEDSYS/demos/GledCore
gled --noprompt --auto-exit "$GLEDSYS/test/regress/shader_rnr_speed.C(500, 20)"
GLED_RNR_STATS=1 gled --noprompt --auto-exit "$GLEDSYS/test/regress/shader_rnr_speed.C(32768, 20, 100)"
```

The GL driver draws renderables unless `GLED_RNR_RENDERABLES=0`, which
each driver reads once. At the draw of a lens the traversal asks its
renderer to `Fabricate`, which hands the driver the `Renderable` of the lens
(`RnrBase/Renderable.h`: a shared mesh, the kind of drawing, a transform and
a colour); `Sphere`'s renderer does. The driver draws it with the shaders of
the shader path above, binding only what differs from the draw before: the
program, the mesh and the uniform blocks of the render state. A render
state's blocks are built from the state taken at its first renderable and
uploaded once per render. When the renderer hands none, or the renderable
falls back, the traversal flushes and calls the renderer's `Draw`, which for
`Sphere` is `gluSphere`. The driver also flushes before the other ops of
renderers not marked `BatchSafe`, at the end of the traversal and before the
transparent pass. A renderable falls back in a display-list
compile, without GL 4.5, and in a state the shader does not draw: a face in
line or point mode that can show, a texture other than the draw's own
(below), a program, a colour that colour material froze, and
a transform without an inverse (a radius or a scale of 0). A draw of several
parts, as a Crawler's body and barrel or a surface's faces and points
(`RnrDriver::SubmitRenderables`), is drawn whole or falls back whole.
Validation prints
`... vertex array bound at the draw of <Glass>` when a `Draw` finds the
renderable program or vertex array bound, which `run_demos.sh` counts as a
failure, and at exit, per driver, the renderables drawn, the binds of
program, mesh and render state and the uploads of each block per render, and
the fallbacks by reason.

**`rnr_renderables.C`** draws seven static scenes with the renderable draws
off and on and compares the pictures, which may differ in at most 0.05% of
the pixels by more than 2 levels in a channel: materials, blending and the
light model in sibling scopes; lamps turned on in scopes (`GlobalLamps` as a
node's mod); lamps
(`LampLink`) and mods that change between consecutive spheres of one list;
blended spheres among opaque ones, drawn in the transparent pass; spheres
between `Box`, `Cylinder` and `Text` lenses under mods, the text drawn the
old way, which fails when the driver does not flush; spheres of radius 0
and under nodes of scale 0, which fall back, in one list with spheres and a
box that must all be drawn; and spheres near and far under linear, exp and
exp2 fog, one of them blended and drawn in the transparent pass. It switches the renderables through
`UseRenderables` and counts them through `RenderablesDrawn`, declared in the
macro, as a macro cannot see the driver, and a scene also fails when no
renderable was drawn in it. It must print `rnr_renderables: all passed`;
with a directory it keeps the pictures:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_renderables.C
```

`shader_rnr_speed.C` times the renderable draws as its second way, after
`gluSphere`; leave `GLED_RNR_RENDERABLES` unset for it.

A second backend can be fed beside the GL driver: a receiver
(`RnrRenderableReceiver`, `RnrBase/Renderable.h`) set for a render gets
every renderable that a `Fabricate` submits, with the values of its render
state, and the render's camera and background, also those that fall back in
the GL driver; not in picking and not in a display-list compile. `PovWriter`
(`RnrBase`) writes them as a POV-Ray 3.7 scene; each mesh goes once to
`meshes/` beside it, in a file named by the MD5 of its entries and the
writer's format version. An object whose transform POV-Ray could not invert
is left out with a comment, and a frame whose mesh or image file could not
be written is not counted. `SetRnrPov(file)`, declared in a macro as
`UseRenderables` is, makes the next render of a GL driver that is not a pick
write the file, and returns the number written. **`rnr_pov.C`** draws
spheres under several materials, an unlit and a flat light model, blending,
a scaled and a rotated parent, a colour fader and three lamps, two of them
in a scope. In one tick it asks for the file and dumps the GL picture, then
runs `povray` on the file and compares: the pixels that are not background
must agree in all but 0.02% of the picture, and each sphere's mean colour
may differ by 24 levels. The pupil's back faces are filled for it, as
POV-Ray draws no lines. A second frame, with one sphere moved, must write no
mesh file. A third frame is a dump of 2 by 2 tiles: its file comes from the
first tile, whose frustum lies off the view's axis, and POV-Ray's picture
must match GL's picture of that tile; the spheres outside it are reported
so. Three spheres whose transforms have no inverse, one of radius 0,
one under a node of scale 0 and one out of view flattened under a turned
node, must be left out of both files, which POV-Ray must render. A second
argument of 1 or 2 breaks the written files (the camera mirrored, an object
scaled), and the test must fail. It must print `rnr_pov: all passed`; under
`--auto-exit` it ends with status 1 on a failure and 77 when `povray` is not
in `PATH`. With a directory it keeps its files:

```sh
cd $GLEDSYS/demos/GledCore
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_pov.C(\"/tmp/pov\")"
```

A fat `WSSeed` is drawn as a stroke, a second kind of renderable: one
`StrokePoint` of sixteen floats per point (`RnrBase/Renderable.h`), each
segment between two points an instance of a unit patch, placed by the vertex
shader with the cubics of `WSPoint::Coff` and the ring of `WSSeed::ring`,
its frame mixed from the two points' up vectors as `WSSeed::TransAtTime`
does. A point's y and z scales, which the old tube ignores, make the sheath
an ellipse. `EvalStroke` evaluates the same on the CPU. A textured seed's U
and V are interpolated from those its points reached, V a turn further
around, times the seed's scale plus its offset, as the old draw's texture
matrix has them. A thin seed is drawn as a renderable line strip
(`rnr_lines.C`). The old tube is built only when a seed is drawn the old way.
**`rnr_stroke.C`** compares strokes with the old tube scene by
scene (widths and opening angles, also at points with unequal distances to
their neighbours, curves, tensions, `UpFromPoints`, a scaled parent, lamps
and materials, blending, a row of seeds, a seed under a scope of line width
3 and a flat box after it, whose back face shows as lines of the width the
seed's draw gave back, an edit, textured seeds, one with stretch and twist
at its points and one with its length renormalised, their offset and scale
of U and V changed between renders): at most 0.05% of the pixels may differ
by more than 2 levels, 0.2% where a seed leaves its plane and the mixed
frame turns the sheath against the slid one. Most of the rest is an open end
seen from outside: the pupil draws back faces as lines, and a stroke's show
the diagonals of its triangles. It also checks that no tube is built while
strokes are drawn, and the two degenerate cases: a segment of length zero
draws nothing, and a hairpin draws. Its second argument names the scenes;
`row` alone in validation shows the program and the unit patch bound once
per render. **`rnr_pov_stroke.C`** compares the coverage of GL's strokes
with POV-Ray's, which `PovWriter` evaluates on the CPU with twice GL's
steps, and checks that a moved point writes one new mesh file; its third
argument gives the points scales.
**`stroke_speed.C(n, m, tl, pl, secs, moving)`** times `n` seeds of `m`
points as the old tube and as strokes, in four phases, with `moving` a point
of every seed moved every 10 ms:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_stroke.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_pov_stroke.C(\"/tmp/povs\")"
gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/stroke_speed.C(100, 50, 8, 12, 0, true)"
```

Tringula's terrain (`TringuRep`) and its Extendios hand renderables too. The
terrain's arrays are its view's, with a colour per vertex, flat or smooth as
the view says, unlit while a light field is on, the visible patches as index
ranges; with a selection or triangle strips it is drawn the old way, and so
without a light field under a render state that lights nothing, as the old
`Draw` lights it then. An Extendio's mesh comes from the renderer of its
`TriMesh`, which keeps one set of arrays for all lenses of the mesh and
makes it again when the mesh's triangulation stamp moves; with the
Tringula's debug boxes on, Extendios are drawn the old way, and LandMarks
always are. A Crawler's laser cannon is a lit box, one mesh for all
Crawlers, aimed by the turret's two angles and in the Crawler's colour. It
is drawn by its body's program: the driver draws a mesh without colours by a
bound program that reads a colour per vertex, with the draw's colour as the
attribute's value. The driver takes the body and the barrel together or
neither, as when the laser's length is 0. **`rnr_tringula.C`** builds two
planets with hills from a fixed function, so that every run draws the same,
one with patches of 300 triangles, and compares the two ways scene by scene:
flat, smooth, a light field, both, meshes changed in place; the patched
planet whole and close to the camera, where patches are culled by the
frustum and by their normal cones, with Staticos, Crawlers, Airplanes,
Choppers and a smooth Statico with a colour per vertex; there smooth, with a
light field, with debug boxes and with a selection, which fall back, a
Crawler with a laser of length 0, which falls back whole, and under a
positional lamp close by; the planet seen whole under a light model with
lighting off, where the terrain falls back. At most 0.05% of the pixels may
differ by more than 2 levels. It also checks that smooth shading, the light
field and the changed meshes change the pictures of the renderables way. Its
second argument names the scenes; `flat` alone in validation shows the binds
of an instanced draw of Staticos sharing a mesh. Its third, a directory,
gets the last scene written by `PovWriter`, with the terrain's and the
meshes' colours per vertex, rendered there by `povray` and compared with
GL's picture. **`tringula_speed.C(secs)`**, run after `tringula.C`, switches
its scene between the old way and renderables in four phases;
`GLED_RNR_STATS` must be set when gled starts:

```sh
cd $GLEDSYS/demos/Var1
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_tringula.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_tringula.C(\"/tmp/rt\", \"nearlamp\", \"/tmp/rt\")"
GLED_RNR_STATS=50 gled --noprompt --auto-exit --pupil-only tringula.C "$GLEDSYS/test/regress/tringula_speed.C(10)"
```

A `ZGeoNode` (RootGeo) hands the triangles of its volume's mesh, three
vertices each with the triangle's normal, kept once for all nodes of the
volume. When the render state draws both faces as lines, none culled, unlit
or lit one-sided and smooth (`RnrDriver::FacesAsLines`), it hands instead
the edges of its polygons as lines, those the mesh's edge flags mark. A face
in line or point mode makes only draws of faces fall back, so lines are
drawn under any polygon mode. Filled front faces are taken to hide the back
faces, as they do on a closed mesh; a draw of an open surface
(`Renderable::bOpen`), such as a `Board`, falls back whenever its render
state draws back faces unfilled and does not cull them. A node below alpha 1
blends as its render state says, as every glass does: under a sorted
`ZGlBlending` it is drawn in the transparent pass as a renderable and in
place the old way, and without blending in its render state it is drawn
opaque. Lines lit two-sided or flat, faces in line mode partly culled or
partly filled, and `ZGeoOvl` are drawn the old way. **`rnr_geo.C`** compares
the two ways on `simple_geo.root` with the lamps and camera of
`alice_simple.C`: unlit and lit lines, smooth lines, the four cases that
fall back, filled volumes smooth and flat, a subtree as lines among filled
volumes, a colour fader, volumes below alpha 1 under a sorted blending and
without one, which must draw as the opaque scene, see-through volumes in
front of the opaque space frame, which comes after them in tree order, and
over each other, a scale that is not uniform, a lamp close by, a copy of the
geometry among its elements, beside it and on it, so that each mesh is an
instanced draw of two (below), and a colour, a node's visibility and a
node's volume changed between renders. Lines of volumes that touch lie on
each other, and which of them shows turns on the last bit of depth: a far
plane moved by 0.1% changes about 1000 pixels of the old way's own picture.
Under the depth test only the pixels covered count, and the colours are
compared with the depth test always passing. Smooth lines may differ by 5
levels, as llvmpipe smooths the edges of faces in line mode and lines apart.
Each scene must also draw its renderables, a whole number of times the nodes
it draws. The arguments are those of `rnr_tringula.C`; the last scene goes
to POV-Ray, which draws faces and leaves the lines out.
**`geo_speed.C(secs, filled, copies)`** times `copies` imports of the
geometry, as unlit lines or filled, in four phases as `tringula_speed.C`
does:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_geo.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_geo.C(\"/tmp/rg\", \"\", \"/tmp/rg\")"
GLED_RNR_STATS=50 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/geo_speed.C(10, false, 4)"
```

A `GTSurf` (GledGTS) hands its faces as triangles, three corners each with
the face's normal, as `Render` draws them, and its points as a second
renderable, unlit, in the surface's point colour. Both are made again when
the surface stamps its triangulation, which a change of the mesh, of a
colour or of `RnrPoints` does. The driver takes both or neither: a surface
whose faces fall back, such as faces as lines, is drawn the old way with its
points. **`rnr_gts.C`** compares the two ways on a sphere and the x-wing,
tie and space station models of `demos/GledGTS`: lit faces one-sided and
two-sided, points alone and on the surfaces, lit and unlit, smooth, blended
and bigger, a lamp close by with smooth and flat shading, a colour fader on
two of the surfaces, a scale that is not uniform, the station blended at
alpha 0.5, faces as lines, and surfaces made again and a colour changed
between renders. The scenes `alone` and `alonegen` show the sphere alone and
then made again, so that its faces are the only mesh bound and the driver
must take the new arrays by their stamp. The scene `holderfader` adds the
fader to the mods of the surfaces' holder and changes nothing else, so the
surfaces keep the display lists of the scene before, and those must follow
the fader. The arguments are those of `rnr_tringula.C`; the last scene goes
to POV-Ray, which draws the points as spheres, and is compared with GL's
picture on the pixels covered in one picture only.
**`gts_speed.C(secs, order, copies, points)`** times `copies` spheres of
subdivision `order`, with or without their points, in four phases as
`tringula_speed.C` does:

```sh
cd $GLEDSYS/demos/GledGTS
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_gts.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_gts.C(\"/tmp/rs\", \"last\", \"/tmp/rs\")"
GLED_RNR_STATS=50 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/gts_speed.C(10, 5, 9)"
```

A `Box` (GledCore) hands a unit box of 24 vertices, four a face with the
face's normal, with its sides in the renderable's transform; a box with a
side of 0 or less is drawn the old way. Mesa splits a quad along the
diagonal from its first vertex and shades a flat quad by its last vertex,
so a smooth box splits along that diagonal and a flat one along the other,
both its triangles ending on the quad's last vertex; the renderer asks the
driver which (`RnrDriver::ShadesFlat`). The old `Draw` leaves the box's
colour and its last face's normal current; the renderables way gives back
only the colour that colour material tracks, as for spheres.

The GL driver instances renderables. Under an opaque render state, with
blending off, the depth test `GL_LESS` or `GL_LEQUAL` and depth writes on, a
renderable of lit triangles, lines or points without index ranges joins the
open instanced draw of equal render state, mesh, program and widths. The
instanced draws are drawn at the flush, in the order of their first
renderables, each as one instanced call, one of a single renderable too. The
per-draw block of every lit draw, instanced or alone, goes to the uniform
ring, a buffer mapped once, persistent and coherent, which the instanced
program reads by base instance; so instancing needs
`GL_ARB_shader_draw_parameters`. A render writes to one of eight parts of
the uniform ring, and a fence at its end guards the part until the GPU has
read it; a headset frame makes several renders, and with three parts an eye
could wait for the GPU work of its own frame. One instanced program serves
meshes with a colour per vertex and
without. The stats line of `GLED_RNR_STATS` gives the instanced draws, the
draw calls, the uploads of per-draw blocks, which strokes and draws with
index ranges still make, and the blocks written to the uniform ring and the
waits for it, per render. Under any other render state, the transparent pass
among them, a renderable joins only the instanced draw of the renderables
just before it, when they are equal; that instanced draw is drawn before the
next renderable that does not join it, and one of a single renderable counts
as a draw. An instanced call draws its instances in order, so these
instanced draws keep the order of the draws. Strokes and renderables with
index ranges draw the open instanced draws and then themselves. So opaque
draws may change their order within a batch of safe ops, which decides a
pixel only where faces lie on each other. `GLED_RNR_INSTANCING=0` turns
instancing off; `UseInstancing`, declared in a macro as `UseRenderables` is,
turns it on or off from the next render, and `InstancedDrawn` returns the
instanced draws made by then. In validation the driver reports an instanced
draw made under another render state than the state's, or in picking or a
display-list compile. The GL driver keeps the renderables of a render in a
render queue (`RnrRenderItem`, `RnrBase/Renderable.h`), in the order the
traversal submits them, each placed: its render state, its transform in the
global frame, its colour and widths through the fader. A batch is the items
between two flushes. The flush draws its batch, the instanced draws from its
opaque items and the other items in their order, so old draws still come
between the renderables as the traversal has them. The queue is kept until
the next render begins. A receiver gets each item from the queue as it is
submitted, and also the parts of a draw that fall back, which the queue
holds as fallbacks. Each item has a pipeline state, numbered per render: its
render state with the state the draw sets itself (culling, blending, depth
writes, filled faces, a line stipple) or a sky's fixed state. The per-draw
blocks hold an item's transform less the camera origin, the head that the
pupil sets or else the render's eye, and the render block holds the
projection and the view with that origin added back, so that the per-draw
blocks hold small numbers far from the global origin. In validation the
driver reports an item whose render state when it was submitted differs from
GL's state at its draw, a pipeline state that differs from GL's state at its
first draw in a batch, an item whose per-draw block and view differ from its
model-view as one product, and a post op that draws while renderables wait
for the flush; `run_demos.sh` counts all of them as failures. With
`GLED_RNR_CENSUS` the census adds the items of the render queue and the
batches drawn per render; `RnrCensus` names them `items` and `batches`.
**`rnr_frame.C`** compares the two ways with the census on: spheres and
boxes between texts drawn the old way, each over the one before on the
screen under depth `GL_ALWAYS`, where the flush must draw a batch before the
text that ends it; a small scene near the origin and the same scene 2^14 m
away along x and y, which must also agree with each other in each way; the
small scene near the origin and 2^20 m away, seen by a camera turned,
pitched and rolled, which must agree as renderables, while the old way, with
GL's float model-view, is expected to be off there and is not compared; lit
spheres and boxes seen by a camera turned, pitched and rolled, under a lamp
close by; and spheres under thirty plain nodes, a batch each. Each scene
must make its numbers of renderables, items listed, instanced draws and
batches per render. The last scene goes to POV-Ray, whose file must hold
each object once. The arguments are those of `rnr_box.C`:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_frame.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_frame.C(\"/tmp/rf\", \"\", \"/tmp/rf\")"
```

**`rnr_box.C`** compares the two ways in scenes of boxes and spheres: ties
and pillars as `coaster.C` has them, large boxes under a lamp close by,
smooth and flat, pairs of boxes on each other in two colours, where the
first drawn must win in both ways, boxes of many colours between spheres and
under a fader, a box with a child linked three times, boxes and spheres
under depth `GL_ALWAYS`, boxes at alpha 0.5 in the transparent pass, an
instanced draw there, a box on each side of a scope with depth `GL_ALWAYS`,
a scale that is not uniform, changes between renders, a box with a side of 0
among the ties, and a box under a `ZGlPerspective` between two boxes, drawn
with the camera that the `ZGlPerspective` pushes. With it are a blended box
of the scene and a blended box under the pushed camera, which covers the
first on the screen and lies behind it in the world: the transparent pass
draws the scene's first, as the old way does in the tree's order. Back faces
are culled, as the pupil draws them as lines. Each scene must also make its
number of renderables and of instanced draws per render. The arguments are
those of `rnr_geo.C`; the last scene goes to POV-Ray.
**`instancing_speed.C(secs, scene, n)`** draws a scene the old way, as
renderables without instancing and with instancing, in six phases of
`secs` seconds; its scenes are `boxes`, `cylinders`, `n` cylinders of three
shapes, drawn the old way from display lists, `spheres`
at LOD 8, `geo`, `n` copies of `simple_geo.root` filled, `clouds`, `n` puffs
of the three kinds of `coaster.C` under its mods, all in the transparent
pass, and `boards`, `n` boards of one shape textured by two images in turn,
and with none it switches the scene of a macro run before it:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_box.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_box.C(\"/tmp/rb\", \"\", \"/tmp/rb\")"
GLED_RNR_STATS=50 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/instancing_speed.C(10, \"boxes\", 10000)"
GLED_RNR_STATS=20 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/instancing_speed.C(10, \"cylinders\", 5000)"
GLED_RNR_STATS=10 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/instancing_speed.C(10, \"spheres\", 5000)"
GLED_RNR_STATS=50 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/instancing_speed.C(10, \"geo\", 4)"
cd $GLEDSYS/demos/Var1
GLED_RNR_STATS=10 gled --noprompt --auto-exit --pupil-only tringula.C "$GLEDSYS/test/regress/instancing_speed.C(20)"
cd $GLEDSYS/demos/Geom1
GLED_RNR_STATS=50 gled --noprompt --auto-exit --pupil-only coaster.C "$GLEDSYS/test/regress/instancing_speed.C(20)"
GLED_RNR_STATS=5 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/instancing_speed.C(20, \"clouds\", 3000)"
GLED_RNR_STATS=5 gled --noprompt --auto-exit --pupil-only "$GLEDSYS/test/regress/instancing_speed.C(20, \"boards\", 3000)"
```

An `SMorph` (Geom1) hands its tube as lit triangles: the tube's vertices,
its normals made unit vectors, and each quad of its quad strips as two
triangles, split as GL splits a quad strip, both ending on the quad's last
vertex, so that one mesh serves smooth and flat shading. The morphs of one
shape share their mesh, in all Eyes, through a table keyed by the members
the tube is made from. The renderer takes the key with the tube when it
triangulates, so that a member changed between the traversal and the blended
pass does not file a tube under another shape. A mesh goes with the last
morph of its shape; a morph whose shape changes flushes first, so that no
open instanced draw names the mesh. A change of colour makes nothing again.
A textured morph's mesh holds the tube's texture coordinates as `uv`.
**`rnr_smorph.C`** compares the two ways in scenes of morphs: squashed
lakes, one morph linked three times, the half shell of `coaster.C` lit on
both sides, twisted, converging, rotated, open and equal-area morphs under
scales that are not uniform, large morphs under a lamp close by, smooth and
flat, two shapes in turn under a fader, ten pairs each differing in one
member of the shape, a twist, a level and a colour changed between renders,
a textured morph among its equals, whose render writes a POV-Ray file that
must hold it and the others, the sun disc and additive halos of `coaster.C`,
its three kinds of cloud seen from below, two shapes in a pattern of runs in
one sorted scope, and adjacent equal morphs blended in place, and textured
morphs: `images.C`'s Earth and checker morphs and `coaster.C`'s cart shell
and sky. The scenes with instanced draws in order are also drawn without
instancing, by the same program, and the two pictures must be equal. Morphs
under a clip plane are cut in both pictures, one of them blended and drawn in
the transparent pass after the plane's scope; their render writes a POV-Ray
file that must hold the four. Each scene must make its number of renderables
and of instanced draws per render. The arguments are those of `rnr_box.C`; the
last scene goes to POV-Ray:

```sh
cd $GLEDSYS/demos/Geom1
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_smorph.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_smorph.C(\"/tmp/rm\", \"\", \"/tmp/rm\")"
```

A `RectTerrain` (Geom1) in `RM_SmoothTring` or `RM_FlatTring` hands its
triangles: the renderer spawns a TringTvor of its own when the terrain's
request stamp moves and makes the arrays as the old `Render` draws them,
with colours per vertex from the terrain's colours or its ribbon. The
shift of the border and centre origin modes is in the renderable's
transform; the old `Draw` pushes the shift, so that it does not reach the
terrain's children. The quad modes, triangle strips and the size study
are drawn the old way. The renderer makes its mesh anew when colours or
texture coordinates appear or go, and flushes before it refills the mesh.
In validation each renderable waiting in the render queue keeps a hash of
its mesh and index ranges, and the driver prints `... changed before they
were drawn` when they were refilled before its flush, which
`run_demos.sh` counts as a failure.

A `Board`, `RectTerrain`, `SMorph` or `WSSeed` names its image's texture in
its renderable: a value (`RnrTexture`, `RnrBase/Renderable.h`) that the
image's renderer fills, with the GL texture's name, what its texels hold,
the env mode and colour, a stamp and the size, and a vertex entry `uv` in
the mesh. The image's `PreDraw` and `PostDraw` tell the GL driver what GL 1
applies on unit 0 (`PushTexture`, `PopTexture`), and the driver takes a draw
only when that is its own texture or none; a `ZImage` over a subtree, as a
node's mod, stays the old way's for the lenses below it. The shader samples
the texture on unit 1, bound by `glBindTextureUnit`, and combines it by GL
1's four env modes for each kind of texels, the secondary colour added after
it; a flush binds 0 on the units it used. A texture without `uv`, and DECAL
on texels without colour, which GL leaves undefined, fall back. The images'
ops are `BatchSafe`, so textured draws share batches and instanced draws,
the texture's name and its block in the instanced draw's key. Validation
compares GL's unit 0 with what the driver took it to hold, the units of the
textures with what it bound, and the kind of texels of each texture made
with GL's, and prints `... differs from GL`; it prints
`... pushed and not popped` and `PopTexture pops ...` when the images'
pushes and pops do not pair. `PovWriter` writes `uv` and each texture once,
read back from GL, into `meshes/` as a TGA named by its MD5: REPLACE and
DECAL of RGB texels as the image emitting, MODULATE as the image filtered by
the face's colour, DECAL of RGBA texels as the image over the face. Under a
render state that does not blend, the image of REPLACE and MODULATE is
written opaque, as GL shows it, and texels of alpha alone leave the face
untextured. A texture of BLEND, DECAL of other texels, and a texture on a
mesh with a colour per vertex, are left out with a note.

**`rnr_tex.C`** compares the two ways in scenes of terrains and textures:
flat and smooth terrains with colours and without, under a lamp close by and
under a fader, the three origin modes with a box as each terrain's child,
the modes left to the old way, heights and colours changed between renders,
one terrain in the lists of three spheres; four env modes by six kinds of
texels blended in place, a separate specular colour, flat shading over a
checker of single texels, an image changed between renders in its texels,
env mode, link and loading, an image over a subtree as a node's mod,
magnification and mipmaps, `coaster.C`'s light map, images in the order A,
B, B, A, textured terrains in the transparent pass, `images.C`'s boards,
three wraps, boards under a lamp close by, smooth and flat, Text between
textured boards, boards of one shape in two images in instanced draws, and a
textured board then an untextured one of its shape. Each scene must make its
number of renderables and of instanced draws per render. It starts with a
stress for validation: a terrain in the lists of three spheres with 800
spheres between them, its colour changed by a timer while the pupil renders.
The arguments are those of `rnr_box.C`; the last scene goes to POV-Ray,
compared by coverage and by the mean colour in cells, and a second frame
with a board moved must write no image file:

```sh
cd $GLEDSYS/demos/Geom1
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_tex.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_tex.C(\"/tmp/rt\", \"\", \"/tmp/rt\")"
GLED_RNR_STATS=5 gled --noprompt --auto-exit --pupil-only coaster.C "$GLEDSYS/test/regress/instancing_speed.C(20)"
```

With the renderables on, `Text`, `ScreenText`, `TimeScreenText` and the name
labels draw a `ZRlFont` of mode `FM_Sdf`, the default, from distance
fields. Its other modes draw FTGL's fonts the old way: textured glyphs,
contour lines, flat or extruded triangles. A `ZRlFont`'s font is
ROOT's TeX Gyre Heros (`texgyreheros-regular.otf`) by default, which has
every glyph of the starter set below. `FTSdfAtlas` (`Rnr/GL/FTGL.h`)
holds the fields of a font file's glyphs, by default at 86 texels per em
with a spread of 16. One thread, the producer, makes each field with FreeType
from the glyph's outline, or from its coverage bitmap where the outline
fails: ROOT's starter set (ASCII, accented Latin and Greek) when the atlas is
made, and before it any glyph that a text asks for. A string with a glyph not
made yet draws the old way, and FLTK's thread redraws the pupils when the
producer has made the glyphs asked for. A page is 2048 texels wide. Its
height grows in steps of 256 rows, up to 2048, to cover the shelves of
glyphs filled; a full page of 2048 rows is followed by a new page of 256.
When the driver binds a page, it uploads the rows that changed since its last
upload. When the page has grown since, the driver makes a GL texture of the
new height and uploads all rows. The glyphs' texture coordinates are in
texels, and the shader divides them by the size of the texture bound. The
producer caches the pages as PNG in `gled-<user>/sdf/` in ROOT's temp
directory. Both directories are made with mode 0700 and used only when they
are the user's own and not links; otherwise the atlases stay in memory.
`GLED_SDF_CACHE` names another directory, or with `none` turns the cache off.
`FTGLSdfFont` lays text out as FTGL does. Text is UTF-8 however it is
drawn: FTGL's `FTUtf8Next` gives the code points, and takes a byte that
begins no valid sequence as its Latin-1 code point. A `Text` draws in its
lens's frame, lit as its scope; a `ScreenText` or `TimeScreenText` draws in
window pixels (`P_Pixels`); a node's name label draws at the node's origin in
the window (`P_Anchored`), placed by the vertex shader. The shader's edge is
one pixel wide: the field's slope along its gradient, carried to the window
by the derivatives of the texel coordinates, gives the distance from the
outline in pixels. The shader takes 2 by 2 samples below an em of
`SamplesBelow` pixels and where a pixel's footprint is twice as long as wide.
Light text, brighter than mid grey in linear light, has its coverage raised
to the power 1 / `Gamma` of its font, 2.2 by default. Dark text's coverage is
not raised. `EM_ZText` draws RenderCore's ZText edge for comparison.
`PovWriter` writes text as POV-Ray's `text`, a glyph at each pen, and leaves
out text in pixels and text of a font with CFF outlines, which POV-Ray 3.7
cannot read.

**`rnr_text.C`** draws sheets for the eye: Text black on white under a pixel
camera at ems of 10 to 384 pixels, at 0 and 17 degrees, a row per edge
(FTGL's glyphs, the one-pixel edge with one sample and with 2 by 2, and
ZText's edge), with rows of white on black beside the one-pixel edge's rows
up to 48 pixels; a sheet of UTF-8 text; and billboards facing their line of
sight at 24 pixels, turned by 60 degrees at 96 and by 75 at 40. It makes its
atlases in a cache of its own. It checks the decoding of UTF-8 and of a
Latin-1 byte, the pens and advances against FTFont's layout to 1e-4 em, and
each field's box less the spread against its glyph's coverage box within a
texel (`RnrTextProbe`, declared in a macro as `UseRenderables` is). It checks
the ink of each row of the one-pixel edge within 5% of FreeType's exact
coverage at its pens, and at 0 degrees its box within a pixel. It checks the
light of each white row within 5% of the same coverage. The light is each
pixel's value, from 0 to 1, raised to 2.2 and summed, as a display of gamma
2.2 shows it. It also checks a sheet taken again, equal to the pixel; a scene
of labels, a Text, a ScreenText, a TimeScreenText and a button without
instancing as with it; the labels' tiles where the old way puts them; picks
at a label, the ScreenText and the Text, which must give their lenses; the
census of that scene, with the text and the button taken, and no primitive of
a label drawn the old way; a string of glyphs outside the starter set, drawn
the old way first and as fields after the producer's redraw; Heros's atlas
with one page of 1024 rows after the starter set; a row of Latin Extended-A,
which makes the page grow, drawn the old way first and as fields after, and
its ink; the small sheet taken again after the page grew, the ink of its
rows, and the picture against the first, with at most 0.05% of the pixels
more than 2 levels apart; the caches written by the producer alone; and, with
a third argument, POV-Ray's text box within 2 pixels of GL's, of a text in
arial, a TrueType font. With a directory it keeps the pictures, the sheets
also as PNG:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_text.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_text.C(\"/tmp/rt\", \"\", \"/tmp/rt/pov\")"
```

`GLED_RNR_CENSUS=<n>` counts what became of every draw op of a render, by
the class of the lens, and prints the counts per render every n renders and,
at exit, over all renders. A draw op is taken when `Fabricate` returned
true, with the renderables the driver drew, as is an empty draw, with none:
that of a plain node, a scene, a pupil's info or a lens that `ZGlass_GL_Rnr`
draws, such as a list; fallback when a renderable it was handed fell back,
counted by reason; declined when `Fabricate` returned false without handing
one, as a box with a side of 0 does; without when the renderer has no
`Fabricate`; off when the renderable draws are off; and in a list compile when
it ran while a display list was compiled, which draws nothing then: the list's
owner draws it, and is counted. The renderables listed for the transparent
pass are counted as transparent too. Fallback, declined, without and off
draws are old draws. A `GL_PRIMITIVES_GENERATED` query around each old draw,
each other op (a pre or post op, a mod's draw) and the code between the ops,
paused while renderables are drawn, tells which emitted primitives. A render
in which nothing of the old way emitted a primitive is pure. Mixed counts a
draw taken with a part that fell back, which is lost, and a draw that fell
back with a part drawn, which is drawn twice. The line of a class names its
renderer when that is not `<Glass>_GL_Rnr`. Picking renders are not counted,
only how many there were. The pupil's fake overlay, drawn after the render,
is not seen, nor are bitmaps and pixel rectangles, which are not primitives.
The queries slow the render. `GLED_RNR_STATE_STATS` uses the same queries,
so the census stays off with it. `SetRnrCensus`, declared in a macro as
`UseRenderables` is, switches the census from the next render, and
`RnrCensus(glass, what)` returns a count over the renders counted, of a
glass or of all with `""`:

```sh
cd $GLEDSYS/demos/Geom1
GLED_RNR_CENSUS=5 timeout 22 gled --noprompt coaster.C
```

**`rnr_census.C`** checks the census in still scenes, each count exactly per
render: a sphere and a box, taken, among the empty draws of nodes, the
scene, the pupil's info and a list, taken too, in pure renders without old
draws; a sphere under an image in scope, falling back, a box with a side
of 0, declined, and a `GLTesterOne`, without `Fabricate`, each emitting; a
blended sphere, taken, and a blended `GLTesterOne`, whose draw is old
in the transparent pass; and the first scene again while pointer moves over
the pupil, which has a sphere in its overlay, make pick renders, none of
which may be counted. Each scene also counts the items of the render queue
and the batches drawn. The pointer moves come from `python3` with Xlib's
XTEST; `rnr_census.C(false)` leaves that scene out:

```sh
cd $GLEDSYS/demos/Geom1
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_census.C
```

A pick (`Pupil::Pick`) renders in `GL_SELECT` and lists the renderables,
each with the name stack the driver held when it was listed. After it the ID
pass (`GLRnrDriver::PickById`) draws them with a pick variant of the shaders
into a small target: the pixels of the pick region, or 32 by 32 for a
projection without a pick matrix, as the headset's laser has. Items of one
mesh make one instanced draw, split only by their cameras, clip planes,
culling and widths; strokes and items with index ranges are drawn alone. By
default a pick gives the nearest hit only, of both ways merged by depth; in
the list mode (`GLRnrDriver::SetPickMode`) it gives every hit, a renderable
with a fragment in the pick volume, hidden or not, with the depth range of
its fragments. The hits of the renderables follow those of `GL_SELECT` in
the pupil's selection buffer, in its layout. For the nearest renderable
that asks for SubIds (`bPickSubIds`), a second pass gives the instance and
the triangle in its mesh under the pick, in its innermost name-stack entry
(`fSubIdInstance`, `fSubIdTriangle`): a seed's segment is an instance, a
terrain's cell two triangles. A pupil with an overlay picks the overlay alone
first, and the scene alone only when the overlay gives no lens, so the two
never share a depth test. In the default mode and with a pick region, the
overlay alone is picked by the pointer rule: the element at the pixel under
the pointer, else the only element in the pick region, else nothing. An
element is a name stack, and a record of `GL_SELECT` counts as an element
away from the pointer. A pick first sets GL's state as a frame does before it
renders, as the render states start from it. `RequestPick(x, y, n, list)`,
declared in a macro as `UseRenderables` is, makes the next draw of a pupil
pick `n` times at a window pixel, `y` down, and `PickResult` returns the
seconds the picks took, the window's size, and the lenses of the last pick
with their depths and name stacks. **`rnr_pick.C`** picks at known pixels
with the renderables off, where `GL_SELECT` finds every glass, and on, where
the ID pass finds the renderables: a sphere, a box and a cylinder under
nested nodes, a sphere drawn the old way under a texture in scope, and a
button; on the view's axis a sphere drawn the old way before a renderable
box, a renderable sphere before a box drawn the old way, and a renderable
sphere before a renderable box; a box under a `ZGlPerspective`, drawn with
the camera it pushes, before a wall of the scene; a seed picked at two of
its segments; and a terrain at two of its cells. Both ways must give the
lens expected on top, the same name stacks and depths within 0.5% of the
distance, and in the list mode the same lenses, the ones expected where
given. With the renderables on, the seed's innermost name must carry the
segment, and the terrain's a triangle of the cell
(`RectTerrain::TriangleCell`):

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_pick.C
```

A headset's hover takes its pick from the render queue of the last eye render (`GLQueuePick`), made with
`GLRnrDriver::SetQueuePickable`. It is the right eye, which culls by planes about both eyes' views, or the left eye when
only it is drawn.
After the frame is handed over, the ID pass draws the queue's items again with the laser's camera in place of the
eye's, into a buffer of the ask, and a fence follows. The pass leaves out an item when the box of its mesh, placed by
the item's transform, lies wholly outside one plane of the laser's volume. For lines and points the side planes are
widened by half the width plus a pixel of the pass's 32 by 32 target, for faces by a pixel. A stroke has no box and is
always drawn. `GLED_XR_QUEUE_CULL=0` draws every item. The next frame's input step reads the buffer when the fence is
signalled, without waiting, and the hover gets the answer before the cortex perceives. The answer follows the old pick's
rule: of the hits within 5 cm of the nearest, the node deepest in the tree, the nodes the headset rides skipped. A
hit's node comes from the lens of the item's renderer and that lens's parents, where the old pick reads the name stack.
The queue refuses an ask when no render to pick from is noted, when a render ran since, when that render drew the old
way, when that render culled a lens or a part and no part of the laser's volume is in the view it culled by, when its
readback slots are all pending, or when the ID pass cannot run. The old pick then runs, after every other ask of the
frame. An answer not read back by the second input step after its ask is dropped. In the eye render made for these
picks, `WSPoint`'s disk and sphere and `WGlMarker`'s pick sphere are listed and not drawn (`Renderable::bPickOnly`), and
the marker's drawn parts are never picked (`bNoPick`).
`GLED_XR_QUEUE_PICK=0` gives the hover the old pick. `GLED_XR_PICK_CHECK=1` makes the old pick too at each ask, and
prints each ask whose node, refused node or distance, by more than 0.5%, differ. It also runs the exact check: each ask
draws the ID pass without the cull too, into a second buffer, and the collect compares the two item by item. An item
the cull left out must have no fragment, and a drawn item the same two depths, bit for bit. Every 600 frames `PupilXr`
prints the queue's asks: served, late, dropped, let go before their answer, refused by reason, not wholly in view, and
those the check compared and found to differ. It also prints the items per ID pass that the pass could draw, culled
and drew, and the asks that the exact check compared, with its culled items that had a fragment and its drawn items
with other depths.

`RequestQueuePicks(n, rays, ridden)`, declared in a macro as `RequestPick` is, makes a pupil pick along n rays after its
next draw, as a headset's laser picks, or in the grip's box about a ray's point. Per ray it renders its view for such
picks, picks from that render's queue with the exact check and waits for the readback, then picks the old way.
`QueuePickResult` returns a line per ray. **`rnr_queue_pick.C`** asks along 24 rays: at the collars of a seed and
through their holes, at its tube, at a thin tube, at a marker and its region's wall, at a blended puff, at the floor's
grid and at a ridden sphere, into empty space, from a hand below the view, and two out of the view. It also asks with
the grip's box, 10 cm across, on the top of the marker's sphere and in empty space. Where the queue serves, both picks
must give the same node, refused node and distance within 0.5%, and the queue the node expected. The two rays out of
view must be served, as the scene has no lens or part that the render culls. The exact check must find no difference on
any ray, and the rays into empty space and out of view, and the box in empty space, must draw only the seed, which is a
stroke. With a glass drawn the old way shown, every ray must be refused for it, and the old pick must give what it gave
before. With a box under a `ZGlPerspective` shown, the queue must give what it gave before; the old pick draws that box
into its whole target with the camera the perspective pushes, and takes it along every ray. It must print
`rnr_queue_pick: all passed`:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_queue_pick.C
```

A pupil renders each mono frame into its frame target (`GLFrameTarget`), a framebuffer of colour and depth textures at
the window's size, and a full-window pass of the GL driver copies the target into the window's back buffer. Dumps render
into the target too. `GLED_PUPIL_FRAMEBUFFER=0` draws the frames into the window, as stereo pupils always do. In a
context without GL 4.5 everything, dumps included, goes to the window. For frames in the target, `PupilInfo`'s `Samples`
gives it more samples, resolved before the copy, and its `ColorRange` `CR_Float` makes it RGBA16F: the lit shader keeps
colours above 1 there, the copy clamps them, and a dump reads the clamped copy. `RequestWindowRead(file)`, declared in a
macro as `RequestPick` is, makes the next frame that a pupil draws other than a dump write the window's pixels to a TGA,
as a dump writes it, after the copy and before the swap. `WindowReadResult` returns the window's size, the target's
size, samples and format, the framebuffer objects the target made, the new contexts and the GL errors that the pupil's
draws met, and the target's largest colour channel and its pixels above 1, before the copy clamps them. After a frame
that drew an overlay it also returns the box of the overlay target's pixels with alpha, the box of the overlay's items,
the overlay's elements and the pairs of them whose boxes overlap.
**`rnr_pupil_fb.C`** takes each shot as a dump with the fake overlay and as a window read, which must be equal:
`rnr_frame.C`'s scenes; resizes to 512 by 384 and to 800 by 600, and back; 2 by 2 tiles; the turned scene with 4
samples, which may differ from one sample only next to an edge of the one-sample picture; a white sphere under two
lamps whose diffuse colours sum to 1.6, clamped, in a float target, which must hold values above 1, and in a float
target drawn the old way, which GL 1 clamps at 1; blending by the destination's alpha over a clear colour of alpha 0,
where it records the difference of the window from the dump without the target, as the window has no alpha; and the
pupil's window hidden and shown, which must give a new context and, with the frame target, a new framebuffer object.
No read may report a GL error at the start of a draw. On llvmpipe a frame drawn into the window differs from the same
frame drawn into RGBA8 by a level in a few pixels, so without the target the window must equal the dump within a
level. With a directory it keeps the pictures; with a second, the pictures of a run the other way, the tiles must
equal that run's and the windows within a level, except with 4 samples, the float option and the destination's alpha,
whose differences it records:

```sh
cd $GLEDSYS/demos/GledCore
GLED_PUPIL_FRAMEBUFFER=0 gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_pupil_fb.C(\"/tmp/pf0\")"
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_pupil_fb.C(\"/tmp/pf1\", \"/tmp/pf0\")"
```

With frames in the frame target, the pupil's overlay draws into a target of its own, RGBA8 with its own depth, cleared
to transparent. The full-window pass composites it over the frame, as colour premultiplied by alpha, into the window and
into every dump. A frame that draws no overlay and no fake overlay leaves the target out of the composite. In that
target `GLRnrDriver::BlendFunc` sets alpha factors that keep alpha as the coverage, and a 3D overlay item no longer
meets the scene's depth. The fake overlay draws last into it, as renderables in a render of its own that the census, the render
times and the counts of renderables leave out. A dump leaves the fake overlay out unless `PupilInfo`'s
`RnrFakeOverlayInCapture` asks for it, and a fake overlay left out is drawn after the dump, for the window. Without the
frame target the overlay draws in place, also in dumps.

`WGlButton`, `WGlValuator` and `WGlDirectory` hand their tiles, frames and labels as renderables when the font's mode is
`FM_Sdf`, the labels in distance fields with ROOT's fade-out as a colour per vertex. The crawler's HUD (Var1) hands its
bars and marks, and in picking each bar's quad under its name. A `ZGlPerspective` that is an element of a list holds for
the elements after it, to the end of the list, and its `VM_Perspective` projects with a field of view, near and far of
its own. Each pupil's driver keeps the overlay's element below the mouse and the one pushed, by lens ID and user data,
and the widgets ask it. A label holds a plain tile and a tile below the mouse, so that pupils that hover differently
share its meshes. An overlay event picked by the pointer rule carries the point picked on a renderable
(`Fl_Event::fPickHitPoint`), in the frame of the lens that submitted it, and a crawler's bar takes its value from it.
The headset's panel takes its box from the window pixels of the overlay's items by their meshes' boxes
(`REveRenderData::CtrExtBox`), in every panel render.

**`rnr_overlay.C`** takes each shot as a window read, a dump and a window read after the dump. The shots are the scene
alone; `metagui_test.C`'s widgets under a fixed perspective, a directory with page controls, two buttons and a valuator;
`tringula.C`'s menu under a pixel camera and the crawler's HUD under a true-aspect one; `xr_tools.C`'s buttons; each of
those with the text of their frame styles invisible and visible; a lit sphere drawn with the scene's camera behind a box
and a sphere of the scene; a lit sphere under `VM_Perspective`; two buttons 3 pixels apart and a round marker under a
pixel camera, the rule overlay; and the fake overlay's crosshair, alone and with its view text in the dump, and both
left out of the dump. Through the targets the window must equal the dump, and differ from it where the fake overlay is
left out; the window after the dump must equal the one before. Picks (`RequestPick`) at a button, a directory's entry
and its next control must find the widget innermost, the entry and the control with user data. On the rule overlay they
must find a button under the pointer, the same button one pixel past its edge, nothing in the gap, the marker under the
pointer, and nothing at the marker's box corner. Where the scene's front box is nearer than the 3D overlay's sphere, a
pick must find the box in the scene alone and the sphere, picked first, with the overlay. The macro records the time of
a pick at a button, which stops at the overlay as a pointer's move does, and of one where the overlay has nothing and
the scene is picked after it. With the renderables it checks for each overlay that no two elements' boxes overlap, and
through the targets that the box of the overlay's items, which the headset's panel takes, holds the overlay target's
pixels with alpha. With the pointer, the default, the macro moves over a button, whose tile must change colour and
change back when the pointer leaves. It clicks a button whose callback steps the directory, and the directory's next
control, each of which must step it, and drags the valuator by 40 pixels, which must step its value by 10. It pushes on
the crawler's throttle and wheel and drags along the throttle: with the renderables each must set the bar to the value
at the hit point; without them the bars get no hit point, and it records their values. It then opens a second pupil on
the metagui overlay and dumps both with the pointer away, over a button in the first and over another in the second:
each pupil must show only its own button below the mouse. The pointer needs python3 with Xlib and XTEST on the display,
so the run must be alone on it. With a directory it keeps the pictures. With a second, the pictures of a run with
`GLED_PUPIL_FRAMEBUFFER=0` and `GLED_RNR_RENDERABLES=0`, it compares the windows over the overlay's pixels, leaving out
those where the scenes alone differ. Without text the overlays must be within 2 levels, the premultiplied blend's
rounding. With text, differences above 2 levels may lie only on the text, where a shot differs from its shot without
text, as the distance fields differ from FTGL's glyphs. It records the differences of the spheres and of the fake
overlay left out of the dump:

```sh
cd $GLEDSYS/demos/GledCore
GLED_PUPIL_FRAMEBUFFER=0 GLED_RNR_RENDERABLES=0 \
  gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_overlay.C(\"/tmp/ov0\")"
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_overlay.C(\"/tmp/ov1\", \"/tmp/ov0\")"
```

A pupil's `ZBigSky` (`docs/glasses.md`) is drawn by `Pupil::Render` after
the driver's `BeginRender` and before the scene, in a sky pass of the
driver; outside that pass its renderer draws nothing. The old way loads the
model-view without its translation and with its columns made unit, and draws
unlit, without depth test or writes, filled, with depth clamping. As a
renderable the sky is placed `P_Sky`: the driver takes the view's rotation
the same way, draws it alone, never in an instanced draw, under the same GL
state, and `PovWriter` writes it as a `sky_sphere`. **`rnr_sky.C`** draws a
gradient sky, an image sky and lenses, each scene the old way and as
renderables, at most 0.05% of the pixels more than 2 levels apart, with the
renderables of a render counted. Both ways must also pass these checks: the
sky behind three lenses equals the lenses on a magenta background where they
are and the sky alone elsewhere, within 1 level; the camera moved leaves the
sky's picture unchanged; a near plane beyond the sphere still draws it; the
camera turned by 90 degrees equals the sky turned back; sampled pixels show
the gradient's colours within 3 levels, also looking up, looking down, under
a fader linked to the sky and with a colour that is not white, under which
lighting left on would show, and the test image's sectors, which pins its
orientation; an orthographic pupil draws no sky; a pupil without one shows
the clear colour; a sky in the scene's list draws nothing. The test image is
written by the macro. Its arguments are those of `rnr_box.C`; with a third,
the gradient behind the lenses and the image turned and tilted go to
POV-Ray, whose sky pixels may differ from GL's by more than 12 levels in 1%
and by 6 levels in the mean of a 16 by 16 cell:

```sh
cd $GLEDSYS/demos/Geom1
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_sky.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_sky.C(\"/tmp/rs\", \"\", \"/tmp/rs\")"
```

A `Cylinder` (GledCore) hands its walls and disks as one mesh, made on the
CPU as GLU makes them (`MakeCylinderMesh` and `MakeDiskMesh`,
`RnrBase/Renderable.h`) and shared by every cylinder of its proportions:
the largest radius and the height scale it. A cylinder of height 0 is its
top disk, in both ways. A `Lamp`'s marker, an unlit bulb in the lamp's
colour and for a spot a flared tube along its direction, is a renderable
too, unless the draw turns the lamp on. A `CosmicBall` (Var1) is drawn by
`Sphere`'s renderer and flushes before it draws its history the old way.
**`rnr_solids.C`** compares the two ways: the cylinders of `arc.C` and
`al_test.C` with GLU's corners, seen from above and from below; large
ones under a lamp close by, smooth and flat; under a scale that is not
uniform; pairs differing in one member of the mesh's key; one linked three
times; under a fader; those GLU draws in part or not at all; open
surfaces and a board with back faces as lines, falling back, and culled; disks
of height 0 the same two ways and from below; markers of a positional
lamp, a spot, a lamp at infinity and one in a flat scope, with and without
a fill lamp; a lamp that turns itself on; CosmicBalls with histories among
spheres; and node markup. Each scene must make its number of renderables
and of instanced draws per render. The arguments are those of `rnr_box.C`; the
last scene goes to POV-Ray:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_solids.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_solids.C(\"/tmp/rd\", \"\", \"/tmp/rd\")"
```

A renderable can set its own cull, blending by alpha, depth writes and
filled faces in place of its render state's (`fCull`, `fBlend`,
`fDepthWrite`, `bFilled`). The driver sets them around the draw, makes the
draw fall back by the state in effect, and puts it in no instanced draw;
`PovWriter` writes it under a render state of its own. The pupil hands the
driver the head and one time for each frame, the same for both eyes, and
releases them after the frame (`SetFrameHead`, `SetFrameTime`,
`ReleaseFrame`); a renderer reads the head in its lens's frame with
`GetLocalHeadPos` and the time with `FrameTime`. Without a head from the
pupil the head is the render's eye: in a headset the head is each eye's
until `PupilXr` sets it. A `WGlMarker` (GledCore) hands its sphere and, when
its region shows, the region's wall and ring as renderables. In both ways
the sphere culls back faces and writes depth, also in the transparent pass;
the wall and the ring are unlit, blended by alpha and write no depth; the
wall culls back faces, and the ring culls none and is filled. Both ways test
inside at the head and pulse by the frame time. **`rnr_marker.C`** compares
the two ways: markers seen from outside and from inside a region; the head
put inside a region, the camera outside; a later frame time; regions not
shown; no pulse; under a fader; in a frame of unequal scales, the camera
inside the region by the scale only, then the head put outside; the ring
from below; a large sphere over its ring with a marker behind it; markers
among sorted blended puffs; the camera inside a sphere; a marker without a
region in the opaque pass, under a scope that culls nothing and writes no
depth, before an open tube and two spheres, which show any of the sphere's
own state not given back. It holds the frame time with `SetRnrFrameTime` and
puts the head with `SetRnrHead`, declared in a macro as `UseRenderables` is.
Each scene must make its number of renderables and of instanced draws per
render. The scenes of the head, of the later time and of the head outside
the scaled region must differ from the scenes they change. The arguments are
those of `rnr_box.C`; the last scene goes to POV-Ray, whose mean colour must
be within 3 levels of GL's:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_marker.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_marker.C(\"/tmp/rm\", \"\", \"/tmp/rm\")"
```

A renderable of lines carries GL's line width and, as a draw's own state, a
line stipple (`fStippleFactor`, `fStipplePattern`); the driver draws it with
GL's own line raster, which gives the pixels of fixed function also under a
program. A renderer may hand renderables from its `PostDraw` when the traversal
fabricates (`IsFabricating()`). `PovWriter` writes lines as cones of their width
in pixels at each end, unlit, a stipple as dashes. A `Rect` (Geom1) hands its
grid as lines lit with the plane's normal, shared by rects of one shape; a
`SolarSystem` (Var1) its rings, solid and stippled, each a loop of its own,
and its balls' velocity lines; a `CosmicBall` its history from its
`PostDraw`, in the frame around the ball; an `Amphitheatre` (Geom1) the
stage and chairs that its quadric draws as silhouettes, lit with GLU's
normal; a thin `WSSeed` (Geom1) its line strip, with the old draw's vertices
and texture coordinates. Lines without a normal of their own are unlit in
both ways.
**`rnr_lines.C`** compares the two ways: a lit grid, a wide one, smoothed,
under a fader of colour, unlit; rects sharing a shape, an instanced draw; two
systems of rings; balls with velocity lines, then one ball moved; balls
with histories, one gone round its ring; an amphitheatre; two thin seeds,
textured, then a point of one moved. Each scene must make its number of
renderables and of instanced draws per render. The arguments are those of
`rnr_box.C`; the last scene, unlit, goes to POV-Ray. A pixel
in one picture only counts when the other has none within a pixel; the
dashed rings, whose dashes llvmpipe places a little apart from GL's count
of fragments, must have their number of pixels within 25% of GL's:

```sh
cd $GLEDSYS/demos/GledCore
GLED_RNR_VALIDATION=1 gled --noprompt --auto-exit $GLEDSYS/test/regress/rnr_lines.C
gled --noprompt --auto-exit "$GLEDSYS/test/regress/rnr_lines.C(\"/tmp/rl\", \"\", \"/tmp/rl\")"
```

**`yr_rig.C`** checks `YrRig`, the placement of a scene in a headset's space,
without a headset: recentering puts the ridden frame at the head, facing the
gaze, and recentering at a frame puts that frame's place there, at the
ridden frame's height, its x along the gaze; the head keeps its place in a
ridden frame that turns and moves; one hand carries the scene rigidly and
keeps it level; two hands scale it by their distance; flying keeps the
height; the left stick drives and slides, the right one turns, at the turn
rate, and climbs, as the push squared past
its dead zone, near sideways or up and down working that axis only;
realigning keeps the place and the scale
and turns the ridden frame to the gaze; a ridden frame that pitches and rolls
keeps its up as the headset's up, and in level mode keeps the world's up. It
must print `yr_rig: all passed`:

```sh
cd $GLEDSYS/demos/GledCore
timeout 30 saturn --noprompt $GLEDSYS/test/regress/yr_rig.C < /dev/null
```

**`yr_grab.C`** checks `YrGrab`, a node held by a headset's controller, and
`YrDial`, a knob worked by the hand's motion, without a headset. Held still,
the node keeps its transform; it moves and turns with the hand rigidly and
its transform stays without scale; carried, it keeps its place at the hand
when the scene's placement or its parent changes; left, it keeps its place
in the world, also when its parent moves, and moves only with the hand. A
dial does nothing within its dead zone or
for slow drift, about doubles for 11.5 cm, changes more for a faster move,
stays when the hand stops, and turns a roll across pi smoothly. It must
print `yr_grab: all passed`:

```sh
cd $GLEDSYS/demos/GledCore
timeout 30 saturn --noprompt $GLEDSYS/test/regress/yr_grab.C < /dev/null
```

**`cortex.C`** checks the `Cortex` of a headset's hands without a headset:
scripted frames of data go in, and the test reads each frame's `Impressio`
and what the intentios did through a test effector. A grip takes a node next
to it, else the rig carries the scene with it; the right trigger goes to the
panel, then the scene's handlers, then a laser's hold; a part of a hand
stays with the intentio that took it from its take until the end of the
frame it is given back in, so the scene gets no release for a press a hold
took; a laser take on a hand whose grip carries the scene leaves the grip to
the rig until it opens; B and Y work a hold, else the scene and the binding;
a node the other hand holds, or the headset rides, is refused; losing focus
lets go. A hovering laser ends where it hits the node and carries the
node's name; it is 30 m long, with no name, when it hits nothing. The hover
pick runs after the frame is handed over (the test steps it as PupilXr does),
and the next frame shows its result. An answer that an effector gives later
shows from the frame it comes in. An answer is not shown when its ask was
replaced by a newer one, or when the hover was suppressed or lost focus
since the ask. With cheap answers, as from the eye's queue, a moving laser
asks in every frame, a still one after 8 frames, and an answer still to come
is waited for. A trigger take takes the node the hover shows, or refuses the
one it skipped as ridden, without a pick, and picks when the hover's answer
for a moved laser is still to come. Adjusting works the members that
XrKnobs names: a Sphere's LOD moves in whole steps up to its range's top of
100, and lowering the hand from there lowers it at once; a name the class
lacks gives no knob. A node held on one laser stays there while the other
hand's grip moves its parent, also when the transforms reach the lenses a
frame after they are sent, with the parent in either hand. A hold's readout goes beside the held point, on its side toward the head's
line of sight, keeps that side within 5 degrees of the line, and goes
outward when both hands hold. A hold says in which frames it sent the node's
transform, and gives the transform as it set it, which equals the node's once
the test applies each transform sent. Attention: hover is suppressed unless
XrPick is at hover, and on a laser a hold or the panel has; X suppresses
the panel's percepto; a suppressed percepto reports nothing and, running
again, no false press.
Markers: the head entering a marker's region, a column, pushes it once,
with its callback and a pulse on both hands, and leaving it calls the leave
method, 5 % of the radius beyond the edge; the column's height counts, not
the head's height in it; what the head is in is kept while the place
percepto is suppressed or focus is lost, and what changed meanwhile is
entered or left when it runs again; holding A returns to the last marker
entered, its place under the head, its x along the gaze.
It must print `cortex: all passed`:

```sh
cd $GLEDSYS/demos/GledCore
timeout 30 saturn --noprompt $GLEDSYS/test/regress/cortex.C < /dev/null
```

**`member_offsets.C`** checks the member offsets that project7 writes into the
glass catalog. It loads every libset that has a manifest in `$GLEDSYS/lib`.
Each data member's `fOffset`, where it has one, must equal ROOT's
`TDataMember::GetOffset`, and `ZGlass` must start every glass
(`TClass::GetBaseClassOffset` 0), as `DataMemberInfo::Address` assumes. For
a data member with an offset, `fType` without const and `&` must name the
member's type. A data member
without an offset must be a reference, a static member, or have a set method
that takes another type, as `Crawler`'s `SetThrottle(x)` does. A link
has no offset. The macro prints the counts. It shows that `GetOffset` is
relative to the class that declares the member, with `ZHisto`,
`GledMonitor`'s second base. For `WSPoint`'s `W`, `OM` from `ZNode`,
`Cylinder`'s `LodH`, `CameraInfo`'s `UpRefAxis`, `MetaWeedInfo`'s `ALtRt`,
`MonopodialTree`'s `TrunkAngle` and `Eventor`'s `EventID`, it checks the
type code and the range, reads the member at its address after a direct set,
sets it through a MIR shot through the Saturn and reads it back. For each of
them with a range, it checks that a MIR beyond the range reads the range's
upper end. It checks the special cases: a range that ends at `MAX_ID`, a
range whose ends name members of the lens, `Spheror`'s one entry for
`Color` with an offset, `WSTube`'s `VecA` with an offset, a reference and a
static member. It checks `numeric_type` and `numeric_type_limits`, and
prints the time of a first lookup and read. It must print
`member_offsets: all passed`:

```sh
cd $GLEDSYS/demos/GledCore
timeout 40 saturn --noprompt $GLEDSYS/test/regress/member_offsets.C < /dev/null
```

**`znode_move.C`** checks `ZNode`'s `Move` and `Move3` along the axes of a
sibling and of a cousin, both turned a quarter about z, `Move` along the
parent's axes, and `Rotate` about the sibling's z. A move along a node in no
tree must throw. It must print `znode_move: all passed`:

```sh
cd $GLEDSYS/demos/GledCore
timeout 30 saturn --noprompt $GLEDSYS/test/regress/znode_move.C < /dev/null
```

**`ws_motion.C`** checks the motion along a `WSSeed` and the cart's up, without
a display: `MotionAtTime`'s velocity and acceleration are the derivatives of
its position; with `UpFromPoints` the up is the point's z axis at each point
and a unit vector normal to the tangent between them; `WSWalker`'s flight mode
banks a cart on a level circle by the angle of a coordinated turn,
tan b = v² / (r g). It must print `ws_motion: all passed`:

```sh
cd $GLEDSYS/demos/Geom1
timeout 60 saturn --noprompt $GLEDSYS/test/regress/ws_motion.C < /dev/null
```

**`ws_opening.C`** checks that a point's spread `S` is the sheath's opening
angle, in radians: along a straight seed the half-width grows by tan(S/2)
per unit of length at the point, for distances to the next point from 0.25
to 20 and tensions from 0.5 to 2.5, in `WSPoint::Coff`'s cubic and in the
stroke's `EvalStroke`, whose normal tilts by S/2. Half the angle is held
below 80 degrees. It must print `ws_opening: all passed`:

```sh
cd $GLEDSYS/demos/Geom1
timeout 60 saturn --noprompt --auto-exit $GLEDSYS/test/regress/ws_opening.C < /dev/null
```

**`patches.C`** builds terrain patches on three GTS spheres with
`TriMesh::BuildPatches()` and checks the patch table of `TringTvor`: the reorder
keeps the triangles, the patches tile them, the boxes and normal cones hold
their triangles, each tree node is its two children, and strips stay inside
their patches. It must print `patches: all passed`:

```sh
cd $GLEDSYS/demos/Var1
timeout 60 saturn --noprompt $GLEDSYS/test/regress/patches.C < /dev/null
```

**`dancers.C(which)`** checks the Mountain, which runs the threads of the
eventors, the dancers. A dancer must not be on stage without its operator
argument, the one PreDance makes, or a stop, suspend or shutdown faults.
The macro stops a dancer, and suspends another, right after starting it,
holding the eventor's write lock as a MIR does; it shuts the Mountain down
right after a start while another thread holds the write lock; it starts a
WarmAmoeba without a master, whose PreDance fails, twice; it starts an
eventor with the limit of processes at 1, so that the thread cannot be
spawned, and then again; and it runs a Spheror's WarmAmoeba started
through a MIR. A stopped dancer must not run a beat. A Suspend and then a
Stop, from a thread that holds the write lock or as two MIRs shot back to
back to 300 dancers in turn, must let the dancer leave. After a Resume that
comes while the dancer is about to suspend, and after a plain suspend and
resume, the eventor's suspended flag must settle to the dancer's state, with
the beats stopped or advancing to match. `which` is `stop`, `suspend`,
`predance`, `spawn`, `amoeba`, `suspend_stop`, `suspend_stop_mir`,
`resume`, `shutdown` or `all`, the default. It must print `dancers: all passed`;
under `--auto-exit` it ends by itself, with status 1 when a check failed:

```sh
cd $GLEDSYS/demos/GledCore
timeout 60 saturn --noprompt --auto-exit $GLEDSYS/test/regress/dancers.C < /dev/null
```

Once gled has begun to exit, the exit must end within 30 s. If it has not,
gled prints the step the shutdown is in to stderr and aborts with a core.
**`exit_paths.sh`** runs each case of `exit_paths.C` in its own `saturn
--auto-exit` and checks how the exit ended:

- `terminator_control`: an ordinary exit, status 0.
- `terminator`: a SIGSEGV sent to the Gled Terminator, the thread that runs
  the shutdown, ends the process with status 11.
- `foreign_exit`: a `std::thread` finishes the core task, so the exit begins
  in a thread Gled did not start; status 0.
- `fault`: a dancer faults under its eventor's write lock, which stays held,
  and the shutdown hangs in `Saturn::Shutdown stopping MIR shooters.`. Gled
  aborts at the deadline with status 134, about 40 s after the start.

The fault case leaves a core in `coredumpctl`, unless cores are off:

```sh
regress/exit_paths.sh <outdir> [<case> ...]
(ulimit -c 0; regress/exit_paths.sh <outdir> fault)
```

## demos/

```sh
demos/run_demos.sh <outdir> [<LibSet>/<macro>.C ...]
```

Runs each demo for 22 s and checks the exit status (124), the log (no crash,
heap-corruption, cling or ROOT error lines) and that the GUI message loop
exited. A gled still running 10 s after timeout's SIGTERM is killed, and
the demo fails with exit status 137. A macro that does not exist fails.
The demos are taken from `$DEMOS_DIR/<LibSet>`, `$GLEDSYS/demos/<LibSet>`
by default.
Without a list it runs the 14 base demos of GledCore and Geom1.
`<LibSet>/<a>.C+<b>.C` runs the macros one after the other in one `gled`,
for add-ons such as `XrdMon/xrd_suck_udp.C+xrd_udp_tree_writer.C`. The
exit status is the number of failures; each log is kept in `<outdir>`.

## cluster/

Every demo runs in one process. `run_cluster.py` starts headless `saturn`
processes on localhost — a sun with moons, and moons of moons — drives them
through phases with `cluster_node.C` (build, mirror, modify, dump), and checks
that every queen ruled on several Saturns has the same structure, content and
IDs on all of them, and that every modification arrived. Exit status 0 means
PASS. Each Saturn gets its role and run directory from `CLUSTER_ROLE` and
`CLUSTER_RUNDIR`; the script starts a phase by writing `go.<phase>` there,
and each Saturn answers with `done.<role>.<phase>` or `fail.<role>.<phase>`.

```sh
cluster/run_cluster.py --rundir <scratch dir>/basic                 # ~40 s
cluster/run_cluster.py --scenario scale --fanout 3 --chain 2 --rundir <scratch dir>/scale
cluster/run_cluster.py --compare-only <rundir>                      # re-check dumps
```

`scale` runs a sun with `--fanout` moons and a chain of `--chain` Saturns under
it; every moon writes into the sun's queen at once.

With `--hostpool H1,H2,...` the Saturns are spread over several hosts and run
through a site wrapper, `<remote-base>/run-in-container.sh <command>`
(`--remote-base` defaults to `$GLED_T2_BASE`), which must make the build tree
available at its local path and source `build_env.sh`. Saturns are started
through existing ssh master connections, `/tmp/claude-$UID/<host>.sock`.

## signals/

**`sigtest.sh`** starts `gled --run --noprompt --logflush` with a macro from
this directory, waits for a line of output, sends a signal (`SIG=INT` for
SIGINT, default SIGTERM) and times the exit:

```sh
signals/sigtest.sh out.txt 'canvas batch' canv.C --root-web server:8899   # start-up
signals/sigtest.sh out.txt 'pump start' late_loop.C                        # in the event loop
```

- `canv.C` with `--root-web server:8899` is the start-up case: after the macro,
  `TWebCanvas` waits about 30 s for a browser, pumping events. A SIGTERM or
  SIGINT sent then must be held until the event loop starts; gled exits when
  the wait ends.
- `late_loop.C` pumps events for 10 s from a timer after the event loop has
  started. Gled must exit right after "pump end".

**`ctrlc_pty.py`** runs gled with the ROOT prompt on a pseudo-terminal, types
Ctrl-C once a line of output appears, then `.q`:

```sh
signals/ctrlc_pty.py out.txt 'loop start' --logflush startup_loop.C
```

Expected: `*** Break *** keyboard interrupt`, no "loop end", the prompt, and
exit status 0 after `.q`.

## auth/

```sh
auth/run_auth.sh <outdir> [<port>]
```

Makes key pairs with `gled-auth-init` in `<outdir>`, starts a sun with
`--auth` on `<port>` (default 9161) and connects a `saturn` to it, once
for each case:

- matching keys, and a 1024-bit sun key with 2048-bit client keys: the
  client connects;
- a client private key that does not match its public key, an identity the
  sun does not know, and a guest: the client is denied, with the reason in
  its log;
- the sun runs `macros/std_auth.C` and the client asks for the group
  identity `@test` (`attach_group.C`): refused when the group file lists
  `xsaturn`, granted when it lists `saturn`;
- with `DISPLAY` set, a `gled` runs `macros/moon.C` and its Eye logs in as
  `mercury`, through the sun's direct socket: with the right key it
  connects, with a wrong key it is refused and `gled` still exits on
  SIGTERM.

Takes about two minutes; the exit status is the number of failures.
