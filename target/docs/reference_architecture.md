# Architecture

kodanuki is a spectral path tracer for scenes written in its own SDF
language (reference_language.md). A tiny core says what a path tracer
is, as a loop of named steps; plugins do the work. A still and the
frames of a clip are the same loop with different plugins.
The viewer, a program of its own on the GPU, is described at the end
(The viewer).

## Repository

```
Makefile          SCENE and CONFIG; render, viewer, terminal, test,
                  export, clean
scenes/           the scenes, .sdf, and standard.sdf
source/           the renderer: render.cpp, core/, plugins/,
                  and the foundation (shared, math, sdf, syntax);
                  the renderer in the terminal: terminal.cpp;
                  the viewer: viewer.cpp, viewer/, shader/
target/           everything else (rule 51):
  CMakeLists.txt  the build; it generates the plugin list
  workflow.py     what the Makefile's targets run
  configs/        the plugins and settings a frame is drawn with, .toml
  docs/           index.md, reference_*.md, task_*.md
  tests/          the checks, one program; generic.cpp holds the
                  generic test of every point
  tools/          stats, benches, comparisons, within-noise.py
  export/         the Makefile and readme the portable zip carries
output/           everything generated: build*/, frames, the zip
```

`make render` builds and draws `SCENE` with `CONFIG`'s plugins and
settings into `output/<scene>.ppm` (graded) and `.pfm` (linear);
`make viewer` builds the viewer and opens `SCENE` in its window,
upscaled (the tree's work on 3 threads, its builders on the rest the
caller allows);
`make terminal` builds `kodanuki_terminal` and prints `SCENE`, drawn
with `CONFIG`'s plugins and settings at the size of the terminal
window, into the terminal;
`make test` runs the checks; `make export` builds the renderer and the
viewer for any x86-64 with AVX2, once for each set of plugins the
configs build off, and zips them with the viewer's SDL3 libraries, the
scenes, the configs and the workflow into
`output/kodanuki-<version>.zip`; `make clean` deletes `output/`. Three
configs come with it: `render_final.toml` (final frames, no plugin
whose effect is Biased), `render_fast.toml` (quick frames at tolerance
4, every plugin at its default) and `reference.toml` (the simplest
exact plugin of every point).

## Layers

Every dependency points downward:

```
render.cpp               parses the command line, calls render()
terminal.cpp             the same at the terminal's size, with sink/terminal
plugins/<point>/<name>/  everything that does work
core/                    types, steps, points, plugins, workers, the loop
syntax                   lexer, parser, evaluator, compiler
sdf                      programs, number types, scene data
math                     vectors, frames, random numbers; wavelengths,
                         Spectrum4, RGB upsampling, CIE
shared                   grade, PPM, PFM; inParallel(); the command line
```

`shared` and `math` sit side by side at the bottom: neither includes
the other or anything of kodanuki; the split is only whether a tool is
mathematical (rule 57).

A plugin depends on the core, the foundation, the plugin that owns its
point and the plugins its `needed` hook names (as `execution/packets`
names `geometry/tree`). The core never names a plugin: the build globs
`source/plugins/*/*/plugin.h` and generates `everyPlugin()`. The core
renders nothing on its own; `target/configs/reference.toml` names the
simplest exact plugin of every point, and that set is the reference for
correctness. Performance is measured with the plugins a config chooses.

## The loop

`render()` (core/render.h) opens the renderer and runs its frames:

```cpp
while (nextFrame(renderer)) {     // Source plugins: time, scene, camera, what changed
	buildWorld(renderer);         // Geometry, where the scene changed
	prepareFrame(renderer);       // the frame's place in its sequence
	frameBeyond(renderer);        // the same for the worlds its portals lead to
	drawFrame(renderer);          // preparations, passes, the shown image
	closeBeyond(renderer);
	deliverFrame(renderer);       // Sink plugins
}
return closeRenderer(renderer);
```

`drawFrame` runs the preparations whose inputs changed, then the pixel
pass in rounds: a Stopping plugin that judges noise draws a trial of
every pixel first and the rest after (two rounds), a fixed count draws
one. Then the shown image (each pixel's estimate's mean plus what the
preparations brought it) and what the frame keeps for the next.

A pass runs on the workers (`onWorkers`, core/worker.h): every worker
takes tiles off one counter, opens each, traces it and places it into
the frame under one lock. Tracing a tile is the batch loop
(core/worker.cpp):

```cpp
while (launchWalks(renderer, pass, worker)) {
	extendRays(renderer, worker);     // Execution: rays to hits
	arriveAtHits(renderer, worker);   // Transport: a hit becomes a vertex
	connectLights(renderer, worker);  // Transport: answered lines add light
	scatterWalks(renderer, worker);   // Transport: the next ray, or the end
	foldWalks(renderer, pass, worker);
}
```

A walk waits on one ray at a time, and a vertex's lines to light are
tested one after another, so a batch holds walks in different phases
(`WalkPhase`, core/batch.h); each Transport step takes the walks whose
answered ray belongs to it. `LoopStep` (core/step.h) names every step
of the frame and of a worker.

### Worlds beyond

Every other scene file a portal names (reference_language.md,
Portals), or one of a file so named, is a world beyond
(`Renderer.beyond`, core/render.h): a renderer of its own, with its
file, world, preparations and states, loaded once when the run opens.
It draws no frame, so it takes no Source, Sink or Observer and none of
the plugins whose preparation reads the camera. `frameBeyond`
evaluates each at the frame's time, builds its world and opens its
Transport's frame (`openedBeyond()`), which the walks that come
through a portal read until the frame is drawn; its camera is the
frame's, taken through the first portal that leads to it. `worldOf()`
counts the worlds, the run's own 0; `Renderer.leads` says which each
portal of a scene leads to. The worlds share the tree's memory evenly
(`Choices.worlds`).

A slot's ray carries its world (`Pool.worlds`) and the Execution
plugin answers it in that world's geometry: `execution/packets`
answers the rays beyond one at a time, counted as rays of no packet.
A walk carries it too (`Path.world`), and each Transport step reads
the tracing of the walk's world. Portals are the offline renderer's only.

### Passes

A pass (`Pass`, core/worker.h) is a launch and a fold around the same
middle steps:

| pass | launches | folds into | lives in |
|---|---|---|---|
| pixel pass | the samples the Stopping plugin says are owed | each pixel's `Estimate` | core/frame.cpp |
| light pass | light paths | splats | `strategy/join` (pass.h) |

## Points

A point is a place in the loop that plugins fill (`Point`,
core/plugin.h). The core calls the chosen plugin's hook through a
pointer, once per batch, frame or run.

| point | step or hooks | chosen | plugins | contract |
|---|---|---|---|---|
| Source | `nextFrame` | in order | `source/scene` | sets the frame's time, scene and camera and what changed; false after the last frame |
| Geometry | `buildWorld` | one | `geometry/sphere_trace` (reference), `geometry/tree` | what rays meet; hits agree with sphere tracing within the tolerance |
| Stopping | `trialSamples`, `allottedSamples`, ... | one | `stopping/fixed_count` (reference), `stopping/confidence_interval` | how many samples a pixel draws and how many share a first vertex; pixels stay independent, the mean stays the reference's |
| Execution | `extendRays` | one | `execution/single` (reference), `execution/packets` | gives every waiting ray its hit; the frame stays within noise |
| Transport | `arriveAtHits`, `connectLights`, `scatterWalks`, the walk hooks | one | `transport/paths` | what a path does at its hits |
| Sink | `deliverFrame` | in order | `sink/file`, `sink/frames`, `sink/terminal` | hands the shown frame out |
| Observer | `observed`, `tallied` | in order | `observer/progress`, `observer/metrics` | is told of the steps; changes nothing |

A preparation is not a plugin of its own: it is the `prepareFrame` hook
of the plugin it serves (`geometry/tree`'s frame work,
`sampler/sky_map`, `sampler/glowing_surfaces`, `sampler/toward_mirrors`,
`sampler/highlight_guide`, `strategy/join`'s light pass). Its `Plugin.reads` names what it reads, and it runs again
on every Cut and on each change of what it reads: `Camera` on Moved,
`Lights`, `Looks` and `Shapes` on the change of that name (a
preparation that reads glowing surfaces reads `Looks`); `Plugin.after`
orders it after the preparations it reads.

### Owned points

A plugin may own points whose members run per ray or per vertex. The
owner keeps a `switch` over its members in one dispatch file, which
link-time optimisation inlines; each member is still a folder of its
own, a plugin with `Point::Owned`.

| owner | point | members |
|---|---|---|
| `geometry/tree` | Detail | `detail/focus_on_view`, `split_hidden_primitives`, `split_crowded_leaves`; by distance always |
| `geometry/tree` | Build | `build/cut_long_programs`, `face_slabs`, `shared_coefficients`, `faced_hits` |
| `transport/paths` | Strategy | `strategy/join`; meet and aim always |
| `transport/paths` | Sampler | `sampler/sobol`, `highlight_guide`, `each_lamp_first`, `sky_map`, `glowing_surfaces`, `toward_mirrors` |
| `transport/paths` | Feature | `feature/absorption`, `atmosphere`, `clouds`, `coats`, `dispersion`, `path_rules`, `scattering`, `sky_layers` |

A Detail or Build member keeps hits within the tolerance (the
compression passes and face slabs change no bit; faced hits change
normals by float rounding of the face). A Strategy or Sampler member
keeps the mean. A Feature member adds scene content: language fields,
scene data and shading.

## Plugins

A plugin is one struct value (`Plugin`, core/plugin.h): its name (its
folder, as `execution/packets`), its point, its effect (`Exact`,
`Consistent` or `Biased`), its `Hooks` (plain function pointers, null
where it fills none), what its work reads, and the preparations it
runs after. Its folder holds `plugin.h`/`plugin.cpp`, whose one
function returns the struct, and any files of its own.

- **Choosing.** One build holds every plugin. `--use point=name` (or
  `name+name` for a point that takes several) chooses at run time; a
  config's `[plugins]` block is turned into those flags by the workflow
  (rule 51). `useKeys()` (core/options.h) lists the keys.
- **Building off.** A plugin whose code asks `pluginBuilt()` may be
  built off (CMake's `-DOFF`): its `plugin.cpp` is left out, so the
  registry does not list it, and its code takes the plain way. The
  configs build off `build/faced_hits`, `feature/clouds`, `feature/coats`
  and `feature/path_rules` this way.
- **State.** A plugin keeps typed state at three lifetimes, each held
  by the core as one opaque slot that only the plugin's own accessor
  casts (rule 54): the run's (`Renderer.states`, `keptState()`,
  `stateOf()`), kept across frames (`History.states`: a preparation's
  tables while nothing it reads changes),
  and the worker's (`Worker.walks`, the Transport's walks; `Worker.held`,
  a pass's tile). The Transport's state of a frame is
  `Renderer.drawing.transported`.

## Workers

- A worker (`Worker`, core/worker.h) owns a pool of slots (`Pool`,
  core/batch.h: each slot's phase, kind, ray, hit and sample), the
  Transport's walk of each slot, the pattern registers, and what the
  pass holds of its tile. The steps fill it in place (rule 53).
- A pass (`onWorkers()`) runs one worker per thread (`--threads`),
  each with a pool of `poolCapacity` slots; a worker's step calls the
  chosen plugin's hook (`extendRays`, `arriveAtHits`, ...) directly.
- Pass workers belong to the core. `geometry/tree` builds a node
  and runs a tile on the worker whose ray first needs them (a node near
  the root on the workers waiting for it too). A plugin's own work
  outside the passes may keep its own threads: the tree's object boxes
  and the tiles it runs again between frames.

## Frames: still and clip

- A frame is one delivered image at one time through one camera, an
  instant. `nextFrame` sets the time (`FrameState.time`); the scene file
  is evaluated at it where it read `time` (`sceneAt()`, timed as the
  step Evaluate) and compared with the frame before's part by part,
  which sets the change flags (`Change`, core/history.h): the camera
  Moved, the lights, sky, clouds and stars Lights, the materials, coats
  and groups Looks, the shapes' programs, places and count Shapes; a
  cut of the clip is a Cut. A file that never read `time` is evaluated
  once.
- `buildWorld` runs on Shapes and on Cut. `geometry/tree` keeps its
  tree across frames and builds a cell when a ray first enters it
  (reference_geometry.md, The kept tree): it drops only the cells an
  object whose key changed reaches, so a scene loaded again unchanged
  drops nothing. Its `prepareFrame` follows the frame's camera: it
  grows the region, refines and forgets cells. A move of the camera
  alone builds nothing until rays enter new cells. The preparations
  redo what their flags name; a Cut drops the history.
- **Still** (`source/scene`, `sink/file`): one frame at time 0 or
  `--time`, drawn until the Stopping plugin is done.
- **Clip** (`source/scene`, `sink/frames`): the frames of the file's
  `clip`, each drawn as the still of its time.
- **Terminal** (`source/scene`, `sink/terminal`): the still or the
  clip's frames printed to stdout, a cell of two pixels as the upper
  half block in the upper pixel's colour on the lower pixel's; a
  frame after the first is printed over the one before it.
- While nothing changes, each pixel's `Estimate` carries on into the
  next frame (`History.estimates`); a change starts it over.

## Metrics

- The core runs every step through its step functions (core/step.h),
  which tell the observers the step, the plugin, the worker, how many
  items and how long (`StepEvent`). A step reads the clock only where
  someone is told of it (`Observing`).
- A plugin publishes named counters from its state (`published`,
  `Counter`); it times no step and prints nothing (rule 56).
- `observer/metrics` writes the report; `observer/progress` draws the
  progress line. With no observer on, a step costs one empty check.

## Data between steps

- **The scene:** the loader returns four plain structs together in a
  `SceneFile`, or its first error as a value (`LoadedScene`, rule 19):
  `Scene` (geometry: programs, arguments, leaves, nodes, objects),
  `Looks` (materials with their media and glows, coats, the groups
  rules name, the portals), `Lighting` (lights, sky, clouds, stars) and `Shot`
  (camera, render, grade). Every function takes the smallest of them it
  needs; there is no god struct.
- **The world:** what the Geometry plugin built (`World`, `Geometry`).
  `geometry/tree` keeps one `Tree` for the run: the packed arrays rays
  read, and its `Growth` (node records, object slots and boxes, free
  stores, held tiles), from which a ray's walk builds the nodes it
  enters. Walks take the world as `const Geometry&`; `growingTree()` is
  the one place that casts it to the tree they build (rule 58).
- **Rays and hits:** `Ray` and `Hit` (core/batch.h) hold floats in a
  fixed layout; a kernel computes in double and rounds what it found.
  A ray carries `sharp`: whether its path left the camera through sharp
  bounces only, which the tree builds finer for.
- **Walks:** `transport/paths` owns `Walk`: the `Path` (throughput,
  wavelengths, hero, vertex), the member plugins' state beside it
  (`Companions`, as `GuideState` and `RuleState`), its lines to light
  and the place of the light walk it leads with in the worker's pool.
- **Flat data** (rule 55): what a step reads or writes holds no pointer
  and no container inside an item; between steps vectors, spectra and
  colours are `math::FloatVector`, `FloatSpectrum` and `FloatColour`.
  Each header says what stays double.
- **Sequences:** `History` (core/history.h) holds what a frame leaves
  the next: each pixel's estimate since the last change, and the kept
  plugin states. A frame's `FrameStep` holds its index, lens and what
  changed.
- **Groups:** a pixel's samples run in groups that share a first
  vertex (`split`, reference_language.md). The group's first sample
  walks the camera ray, lights the vertex and waits there
  (`WalkPhase::Branching`); the launch then branches every sample of
  the group from a copy of it (`branchWalks`, `branchedFrom()`). The
  shared coordinates (pixel, lens, wavelengths, the first vertex's
  lights) are drawn by the group's place, the rest by the sample's
  index, and the weighing counts the first vertex's aims once a group
  (`sharedAim()`). The fold keeps the spread of the shared part apart,
  which is what the stopping chooses a pixel's split from.

## The viewer

`kodanuki_view` (`source/viewer.cpp`) is the interactive viewer, on
the GPU: Vulkan compute passes and an SDL3 window. With a scene it
draws the first hit of each pixel's camera ray through the scene's
tree, shaded; without one, a test pattern. It follows no portals: a
shape painted with one shows as a white matte.

```
kodanuki_view scene.sdf [--size w h] [--time t] [--view shaded|steps|normals]
              [--shadows on|off] [--specular on|off] [--shadow-rays n]
              [--upscale on|off] [--near metres] [--threads n] [--builders n]
              [--reserve MB] [--memory MB]
              [--seconds s] [--validate] [--out image.ppm]
              [--headless --out image.ppm [--frames n] [--wait] [--paced]
               [--report report.json]]
```

- **The scene.** The renderer's own front end loads it (`readOptions()`
  with the viewer's size, threads and memory), and the tree is the
  renderer's lazy tree (reference_geometry.md, Drawn while it grows):
  stale nodes kept (not in a headless `--wait` run), its pages kept,
  `--reserve` megabytes reserved (768 by default), tile errors
  forgiven. The shown frame is the scene's render size unless `--size`
  says otherwise; it is drawn at half that each way, rounded up, and
  upscaled, unless `--upscale off` draws it at the shown size.
  A scene that fails to load at the start prints its error and exits
  1. The tree's detail follows the shown size.
- **The frame.** A fixed list of passes (`passes.h`), each a compute
  shader over the frame with the same bindings
  (`source/shader/frame_layout.h`), run in order with one barrier
  after each; a pass the options turn off does not run.
  - `march`: one camera ray a pixel through the tree's arrays, which
    the GPU maps where they lie, into the hits; a node the ray meets
    that is not built is asked for and passed. With each hit, the
    placement its pattern is read through: its leaf's, where the leaf's
    material reads its pattern in the leaf's own space (not `world`).
  - `shadow` (`--shadows`, on): a ray from each hit toward a point of
    the sun's disc (turned with the jitter, so the history blends the
    penumbra), into the sun's visibility; sharp near the surface, loose
    beyond; none without a sun of power. And a short occlusion ray from each
    hit (4% of its distance, at most 2.5 metres, none where that is
    under 8 drawn pixels' footprints; one direction a pixel and a frame,
    turned with the jitter) into how open the sky is around it. And a
    ray toward a point of one other light (of a sphere's disc or a
    quad), the lights taken in turn over the pixels and frames, into
    whether it is seen. A pixel traces `--shadow-rays` rays of each
    kind a frame (1): more settle the shadows sooner at their cost. The
    rays' points are spread over each 3 by 3 block of pixels and moved
    by a random offset a frame. With upscaling, a point seen in fewer
    than 4 frames (as the shades pass finds it in last frame's shades)
    traces at least 4 rays of each kind.
  - `specular` (`--specular`, on): from each hit on a glass, the
    mirror ray and the refracted path through the glass and on (where
    it ends behind a pane, lit by its own ray toward the sun; behind a
    curved glass, as the glass is lit; and by its own ray toward a
    point of each of the two lamps that light it most, spread and
    moved as the shadow pass's, the others taken as seen), mixed
    by Fresnel; from each hit on a sharp metal (roughness below 0.25),
    the mirror ray, which shows the sphere and quad lights it meets on a
    metal smoother than 0.1 (whose gloss then leaves them out). What a
    ray meets is shaded by its flat colour.
  - `shades` (with shadows and upscaling): each hit's shades, the
    shadow pass's sun, sky and lights averaged over the 3 by 3 drawn
    pixels alike in distance and normal, each weighed by its rays, 5
    by 5 for a point seen in fewer than 4 frames, and the mean over
    the frames that saw the point, found through last frame's camera
    (the nearest alike in distance of the 2 by 2 around it), the
    newest taking at least 5% while the point moves a drawn pixel or
    more a frame, and the plain mean of its latest frames while it
    stands still.
  - `denoise1` to `denoise3` (with shades): three a-trous rounds over
    the shades (3 by 3 taps 1, 2 and 4 drawn pixels apart), each tap
    weighed by how near it lies to the hit's plane, how alike its
    normal is, and how far its shades stray from the hit's within a
    few deviations; the deviation is the binomial one of the hit's
    samples over the frames, narrowed by each round.
  - `light`: each pixel's colour: a hit's material colour, or its
    pattern's value through its ramp (read at the hit in its leaf's own
    space, point and normal, as the renderer reads it, or in the world
    where the pattern says `world` or the hit has no placement), shaded by its material as the
    renderer's are, one bounce (a matte, a plastic's body under a GGX
    coat, a metal's GGX, a glow), lit by the sun and by up to 16 of the
    scene's other lights, each as much as the shadow pass saw it, and
    by the sky's light, as open as the shadow pass found the sky (with
    upscaling the smoothed shades, else averaged over the 3 by 3 drawn
    pixels alike in distance and normal); a pattern is read a footprint inside the surface, so a
    pattern that changes on the surface itself shows one side; a sharp
    metal mirrors its specular light, other gloss the sky blurred by
    its roughness; a glass its specular light
    (without that pass, the sky by Fresnel); a miss the sky and the
    sun's disc. The sky is the scene's own, baked at load (`sky.*`)
    into a map, its light on a surface as nine spherical harmonics and
    the share of the sun's power that comes through. Then the scene's
    grade (its exposure and curve) and the sRGB encoding into the shown
    bytes, as the renderer's frames. With upscaling it writes each
    pixel's linear colour and its hit's distance into the lit frame
    instead (the pass's own flag, `litFlag`).
  - `upscale` (`--upscale`, on): the lit frame to the shown size, with
    last frame's upscaled frame. The camera is jittered a subpixel a
    frame through the four shown pixels' centres within a drawn pixel
    in turn (`upscale.*`), so each shown pixel is sampled every fourth
    frame. A shown pixel finds its point (by the distance of the drawn
    sample nearest it) in last frame's upscaled frame through last
    frame's camera, keeps it where a distance there is within 3% of one
    of the nearest 2 by 2 drawn samples', clips it to its 3 by 3 drawn
    neighbours' colours (their mean give or take 2.5 deviations while
    still, 1.25 as it moves; once the camera stood still for 16 frames
    on a scene that did not change, no load landed and no node was
    missing, it is kept whatever the depths and not clipped) and blends this frame's samples in by how
    near they land and how far the point moved (on a camera still for
    n frames, by 1 / (1 + n / 4) at most: the mean of the samples that
    landed, so a still view settles); where nothing matches
    it is this frame upsampled (Catmull-Rom). It writes this frame's
    upscaled frame, which the next frame reads (two history images
    trade places, a pipeline for each way), and the shown bytes through
    the scene's grade, dithered. The history starts again at the
    first frame, on a reload, when C ends the flight, and where the
    drawn size changed; for a few frames after the camera stops a still
    pixel takes its own sample over the moving frames' history.

  The light pass also shows the steps view (the
  cells a camera ray walked, key 1) and the normals view (key 2); the
  same key again shows the shaded view; `--view` headless. The
  scene's patterns become GLSL at load (`looks.*`), which glslc
  compiles into the light pass through memory files; a reload whose
  patterns changed compiles it again, and where glslc fails the light
  pass keeps the last ones and the error shows as a load's would.
  Where glslc fails at the start (none on the `PATH`), stderr says so
  and the light pass is the one built without the patterns, which
  shows each patterned material at its ramp's middle.
  `--near` metres (1000): asks met that near are built first.
- **The tree's work.** Between frames the GPU's asks go to the
  builders (`--builders` threads), nearest first; an ask for a node
  already queued further back is queued again as an ask. The
  shadow rays' asks have their own queue, behind the camera rays' asks
  and the closures' nodes, but a shadow ask
  passed over 3 times is built next, so geometry comes first and
  shadows are not starved. A builder that waits for work
  lends itself to a node near the root. A refined node is folded into
  its place only once its finer node's closure in view is built (every
  branch child in view of it, and of each node below it so), with no
  timeout: the ready ones all at once at the start of a maintenance,
  under the drawing lock, before the scene is loaded, while the others
  stay aside and the old version shows. A builder that opened a node no
  walk comes to yet queues its unbuilt children in view, nearest the eye
  first, behind the camera rays' asks, and
  so does the maintenance for the closures it found missing. A
  maintenance thread readies
  the tree for the view (the reach, the tiles, refinement, forgetting)
  while the GPU draws on, on the tree's threads and the builders': the
  builders pause for it, their queue kept, and go on once the tree is
  readied, while it reads the leaves and the tops. The tiles' leaves
  reach the GPU as each tile is placed. Every scene leaf's placement is
  on the GPU; a tile leaf's only where its pattern is read in its own
  space, from a room of 65536 kept where the scene's tiles may need it
  when the tree is built (none otherwise), and in the world beyond it.
- **Flight.** W/S along the view, A/D to its right and left, E/Space and
  Q/Ctrl along the camera's up and down, Shift four times as fast; the right mouse
  button held turns the view; the wheel scales the speed (1.25 a step).
  Any of them starts the flight from the camera shown, at the distance
  from the eye to the target in two seconds; C ends the flight, and the
  scene's (or the clip's) camera shows again.
- **Clip.** The scene's clip plays by the wall clock and loops; P
  pauses, Left and Right step one clip frame; `--time` shows a still.
  A scene that reads `time` is loaded again at each clip frame's time
  by the maintenance, and the tree follows it; the frame that takes
  the load shows its camera, unless the flight steers.
- **Reload.** R, or a change of the file's write time (polled every
  500 ms), loads the scene again at the clip's time and the tree
  follows it (or is built anew where it cannot). A file that fails
  keeps the scene shown; its error goes to stderr as `reload:
  file:line:column: message` and stays in the window's title until a
  load succeeds.
- **Window.** At most 30 frames a second; the title shows the clip's
  time, the GPU time, frames a second, the asks, the pixels that showed
  a node not built yet and the tree's nodes. Escape or the window's
  close quits; `--out` writes the last frame shown.
- **Headless.** `--headless --out` draws `--frames` frames (frame k at
  the clip's k / 30 s, through its camera: a scene that reads `time`
  takes each frame's load before the frame is drawn) and writes the
  last one's bytes, `--report` their GPU and wall times, asks, stand-in
  pixels and held refined nodes as JSON; `--wait` draws each frame
  again, the builds it asked for waited for, until it asks for nothing;
  `--paced` starts frame k at k / 30 s of the wall clock and takes each
  maintenance when it is done, as the window does.

```
source/viewer.cpp    reads the flags (ViewerOptions), runs the window or headless
source/viewer/
  options.*          the command line
  device.*           Vulkan instance, device, its one queue, command buffer, fence
  memory.*           buffers, storage images, barriers, the read back
  pipeline.*         compute pipelines, their sets, the shaders' SPIR-V words
                     (and the light pass built without the scene's patterns)
  timing.*           GPU timestamps around each pass, the headless report
  link.*             the scene and its tree on the CPU: load, reload, ready for a view
  builders.*         the threads that build the nodes the GPU asks for
  maintenance.*      the tree's work between frames, on a thread of its own
  leaves.*           leaves' words and placements, slots' last leaves for the GPU
  tops.*             the highest point over each column, for skipping air
  upload.*           the tree's arrays mapped for the GPU, its buffers, the frame block
  looks.*            the materials, the ramps' stops, the patterns as GLSL, glslc
  sky.*              the scene's sky baked for the GPU: its map, light and sun's share
  passes.*           the frame's passes as data: march, shadow, specular, shades,
                     denoise1-3, light, upscale
  upscale.*          the upscale pass's jittered camera and last frame's camera
  scene_view.*       a scene drawn on the GPU: link, buffers, passes, step
  fly.*              the flight
  clip.*             the clip's play: pause, step, loop
  watch.*            the scene file's write time
  input.*            the window's events as the person's input
  present.*          the present pass: linear frame to dithered 8-bit levels
  test_pattern.*     the frame without a scene: pattern and present passes
  swapchain.*        the window's swapchain and the blit into it
  window.*           the SDL window and its loop
  headless.*         the same frames without a window, into a PPM
source/shader/       GLSL: march.comp, shadow.comp, specular.comp, shades.comp,
                     denoise.comp, light.comp, upscale.comp, tree.glsl, frame.glsl, shading.glsl,
                     screen.glsl, shades.glsl, upscale.glsl, frame_layout.h
                     (bindings and GPU structs shared with the C++),
                     test_pattern.comp, present.comp, dither.glsl
```

Threads: the main thread owns the window, the input and the GPU's
submissions, and holds the link's drawing lock while the GPU draws;
the builders and the maintenance thread belong to the link, and the
locks they share are named in `link.h` alone.

The window blits the shown rgba8 image into its swapchain, and a
headless run reads the same image back, so both show the same bytes.
glslc compiles the shaders at build time into SPIR-V words the program
carries, and preprocesses the light pass into source the program
carries for the compile at load; nothing is cached on disk. The build makes `kodanuki_view`
only where SDL3, Vulkan and glslc are found, and skips it with a
notice otherwise; `kodanuki` and the tests never need them (the tests
check the flight, `viewer/fly.cpp`, alone). A Vulkan or SDL error
prints its message and exits 1 (rule 19); so does a GPU that cannot
map host memory (VK_EXT_external_memory_host) when a scene is drawn,
or whose push constants cannot hold the passes' camera block (160
bytes; Vulkan promises only 128). The export carries `kodanuki_view`
with the SDL3 libraries it links, which the workflow finds through
`LD_LIBRARY_PATH`; the Vulkan loader and driver come from the system.
