# Enhanced single-player architecture

The desktop and Quest builds run the same simulation. SDL presents one view in a window. OpenXR renders the scene once per eye from the same game state. Driver 2 uses its original campaign and vehicle handling. Imported Driver 1 cities use their own chassis, handling, chase recordings, mission rules and campaign state. The two games share presentation, environment and audio code, and both advance cars and replay inputs at 30 Hz. [Driver 1 disc formats and runtime](driver1-formats.md) · [City simulation](city-simulation.md)

## Build and run on Linux

The enhanced build needs a C++17 compiler, CMake 3.22 or newer, pkg-config, SDL 2.0.18 or newer, EGL, OpenGL ES 3, OpenAL, JPEG and the FFmpeg 5.1 or newer development libraries for libavformat, libavcodec, libavutil and libswscale. The preparation script verifies the pinned ReactPhysics3D archive and extracts it under `.deps/`. PsyCross is part of the source tree.

```sh
./tools/prepare-enhancements.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
build/driver2-import data /path/to/disc1.bin /path/to/disc2.bin
cd data
../build/redriver2 -nointro
```

Run the executable with `data/` as its working directory, including when using an IDE. The importer identifies the Driver 2 discs in either order. A raw Mode 2 image retains movie and speech sectors. To use existing images, set `image` and `image2` in the `[cdfs]` section of `config.ini`. You can also pass the first image with `-cdimage /path/to/Driver2CD1.bin`. The game looks for `Driver2CD2.bin` beside it when a second path is unspecified. The optional Driver 1 importer uses daytime Chicago from Driver 2 and installs a separate pack. Quest uses the same native readers through Java document adapters. [Configuration and startup](../src_rebuild/redriver2_psxpc.cpp) · [Quest installation](../quest/README.md#install-the-game-data-and-start-the-drive)

On the default desktop keyboard, the arrow keys steer and operate the pedals, C changes camera, Esc pauses and F2 opens the ride debug menu when **Debug menu** is enabled in **Options**. Game and menu bindings are separate. While driving, the right stick looks left, right or back while held. On foot, a sideways flick turns the camera. The classic Premake build has its own presentation path. [SDL controls](../src_rebuild/platform/SDL/presenter.cpp) · [Bindings](../data/config.ini) · [Quest controls](../quest/README.md)

## Gameplay fixes

- **Analogue steering.** Both games use the original PlayStation stick response. Press and hold the left Touch thumbstick while steering to engage Fast Steer. It also works with a partially pressed trigger. [Steering](../src_rebuild/Game/C/handling.c) · [Stick range test](../tests/replay_pad_test.cpp)
- **Reverse 180 in Driver 1.** The garage now checks wheel speed at the start of the spin, as the PlayStation game does. Using the body's speed after the physics step could reject a turn that had already reached the required rotation rate. [Garage rule](../src_rebuild/driver1/runtime/garage.h) · [Manoeuvre test](../tests/driver1_controls_test.cpp)
- **Driver 1 road and garage seams.** Nearby tiles now meet at the same grid lines as distant ones, keeping overlapping strips of asphalt from flickering as the camera moves. Lane markings follow the road edge. In the parking garage the renderer checks both the floor and the ceiling before trimming a slab. [City renderer](../src_rebuild/enhancements/render/city.cpp) · [Edge matching](../src_rebuild/enhancements/render/driver1_ground_edges.h) · [Ground tests](../tests/driver1_ground_test.cpp)
- **Burnout on Quest.** The left Touch grip now activates wheelspin in both games, so the Driver 1 garage can count a burnout. Live driving and replays keep the command even when the accelerator is partly pressed. The right grip still applies the handbrake. [Touch controls](../quest/native/quest.cpp) · [Replay test](../tests/replay_pad_test.cpp)
- **Car paint in daylight.** In both games the paint and its highlight now follow the same sun that casts the city shadows. Driver 1 previously lit the paint from a fixed Chicago direction as well. Bright panels retain their texture, and the direct highlight disappears in full shade. Night lighting and the training garage keep their original vertex lighting. [Paint shader](../src_rebuild/enhancements/render/car_paint_shader.h) · [Lighting test](../tests/car_paint_test.cpp)
- **Driver 1 traffic colours.** Miami's yellow cars could have lime-green doors, and cyan bonnets looked green in sunlight. Repainted panels now inherit the original shading without picking up the old paint colour. Nearby and distant cars use a milder daylight tint while sky reflections and sun glints keep the city's colours. [Paint palettes](../src_rebuild/driver1/runtime/paint_palette.h) · [Palette test](../tests/driver1_paint_test.cpp)
- **First-person scale in VR.** The starter cars in Havana and Miami used to appear about 1.1 m wide. They now appear about 1.8 m wide. The cockpit and first-person view on foot use the same scale for both eyes and head movement, including while getting in or out. On foot, the [camera](../src_rebuild/Game/C/camera.c) now starts at eye level with standing pedestrians, about 1.62 m above the ground. Switching to a chase camera changes the scale smoothly. Vehicle physics and collision sizes are unchanged. [Camera transitions](../src_rebuild/enhancements/presentation/drive.cpp)
- **Driving position.** The driver sits up to 8 cm closer to the wheel, depending on clearance in each car. In longer cabins the steering column extends to bring the wheel centre within 42 cm of the driver's eyes horizontally. Most steering wheels are 40 cm in diameter. [Cabin](../src_rebuild/enhancements/presentation/driver_seat.cpp)
- **Mirrors.** The interior mirror measures 23 × 6.4 cm and the wing mirror 14.5 × 9 cm, including the frames. Long vehicles with tall windscreens use upright 17.8 × 40.6 cm wing mirrors. Both mirrors are aimed from the new seat position. The front door windows on two large vehicles in Chicago and Rio now let the driver see the wing mirror. [Mirrors and windows](../src_rebuild/enhancements/presentation/driver_seat.cpp)
- **Driver 2 story recaps.** **Load Game** plays the original recap up to the saved chapter. The US PlayStation discs use their own chapter end frames for the 30 fps films. [Mission sequence](../src_rebuild/Game/C/glaunch.c)
- **Destroy the Yard.** Tanner can walk through the open yard door in Las Vegas. The closed door and the walls on either side still block him. [Tanner's collision bounds](../src_rebuild/Game/C/bcollide.c)
- **Moving mission objects.** Garage doors, gates, lifts, bridge decks, ferries and scripted aircraft use the same frame interpolation as trains and trams. Their collisions and mission triggers follow the simulation ticks. [Event rendering](../src_rebuild/Game/C/event.c) · [Shared pose interpolation](../src_rebuild/enhancements/presentation/rigid_render_pose.h)
- **Police sight across road levels.** In both games, the height check covers regular patrols, close pursuit and roadblocks. A vertical gap of at least 1,000 world units blocks detection, even when a patrol is directly above or below the player. Roadblocks use the height of their parked cruisers. [Police detection](../src_rebuild/Game/C/cop_ai.c)
- **Premature drowning near roads.** Driver 1 uses the four-wheel safeguard from Chicago and Havana. Below the drowning height, the fade starts when all four wheels are over water and have lost contact. The car takes water damage when all four wheels contact water. [Drowning and water damage](../src_rebuild/Game/C/main.c)

## Player settings

Open **Options** on the main menu. Each row shows the current state. Select it to toggle the effect for both campaigns, free rides and driving games. Draw distance, detailed traffic models and the driver-seat camera are permanent features.

| Option | Effect |
| --- | --- |
| Colour grading / Distance haze | City and time-of-day colours / atmospheric blending towards the panorama |
| Sun shadows / Local lighting | Near and far sun shadow maps / lights cast on nearby surfaces |
| Facade details / Tree variation | Recessed windows and other facade geometry / variation in tree size and tint |
| Street scenery / Street events | Added furniture, small objects and wires / interactive incidents |
| Background traffic / Street ambience | Background road vehicles, aircraft and boats / district and pedestrian sounds |
| Water effects / Paint reflections | Waves and reflected horizon / sky reflections on bodywork |
| Impact dents | Bodywork dents around the point of each hit, on top of the original damage zones |
| Smart traffic | Civilian drivers with their own pace, bend braking, a time gap, overtaking, keeping right, junction exits that favour main roads and recovery from jams (adapted from Redriver ReExtended). Mission cars, police, street events and recorded Driver 1 chases keep the original driving. The setting applies from the next game and is stored in its replay |
| Busy streets | Up to 20 civilian cars instead of 14 and 40 pedestrians instead of 30. In Driver 1, cars enter at about 104.5 m and leave at 117 m (normally 76 m and 108 m). In Driver 2, they enter at about 88 m and leave at 102 m (normally 64 m and 94 m). Pedestrians enter about 75 m away instead of 50 m and leave at 96 m instead of 80 m. Police, mission cars and recorded chase traffic keep the original distances. The setting applies from the next game and is stored in its replay |

Menu choices are saved to `enhancements.ini` under the enhancement save directory. An existing `quest-chicago-facade-details` marker supplies the initial facade preference until the menu has saved its own settings. In a new profile facade details, smart traffic, busy streets, the debug menu and the FPS counter start off. Turn on the debug menu using the last row in **Options**. Its **FPS counter** switch controls the in-game frame-rate display. The debug menu's facade control uses the same preference. [Settings and defaults](../src_rebuild/enhancements/settings.cpp)

The following independent percentages in the installation's `config.ini` tune enabled effects. The default is 100. The parser clamps values to 0–200 and uses the default for an invalid value. Turning an effect back on restores its configured strength. Event frequency controls attempts to find a site and participants. Replays restore the density and frequency recorded with the run. [Population and intervals](../src_rebuild/enhancements/city/street_population.h)

```ini
[enhancements]
treeVariation=75
streetDensity=150
eventFrequency=50
ambienceVolume=100
```

To edit the debug build's full configuration on Quest, copy the installed file first to retain the other settings.

```sh
adb -d exec-out run-as io.github.opendriver2.quest cat files/config.ini > config-quest.ini
# Edit config-quest.ini locally.
adb -d shell -T 'run-as io.github.opendriver2.quest sh -c "cat > files/config.next && mv files/config.next files/config.ini"' < config-quest.ini
```

## Ownership and timing

The two games share a vehicle integrator. Their chassis, tyre forces and collision responses are described in [Vehicle physics in Driver 1 and Driver 2](vehicle-physics.md).

| Component | Responsibility |
| --- | --- |
| [Game/C](../src_rebuild/Game/C) and [Game/Frontend](../src_rebuild/Game/Frontend) | Original engine, mission loading, collision callbacks, streaming, replays and disc-authored menus. The enhanced frontend extends the original categories and protects existing campaign checkpoints before starting a new game. |
| [Driver 1 runtime](../src_rebuild/driver1/runtime) | Script execution, save ladder, garage, recorded controls, moving mission targets, original physics, surface queries and conversions for borrowed assets. |
| [Presentation](../src_rebuild/enhancements/presentation) | The drive clock advances game ticks at 30 Hz. Tanner on foot and loose props update at 72 Hz. The clock buffers button presses between game ticks. The frame interpolates poses and restores them before simulation resumes. The cabin fits the car's window openings. Both mirrors sample the same rear scene. The active camera determines whether to hide the player car during a cut. |
| [Renderer](../src_rebuild/enhancements/render) | The city index reads placements and material pages across streamed regions. The GPU renderer batches building groups, roads, ground and water. Lighting uses the same interpolated poses as the bodies that carry the lights. |
| [City simulation](../src_rebuild/enhancements/city) and [actors](../src_rebuild/enhancements/actors) | Street jobs, incidents, clutter, vegetation, replay settings and pedestrian bodies built around animated joints. The pedestrian gallery exposes individual poses. |
| [Traffic](../src_rebuild/enhancements/traffic) | Along-street and crossing traffic uses visual routes outside the gameplay pool. Aircraft and boats use city models. Mission actors retain the original car slots. |
| [Physics](../src_rebuild/enhancements/physics) | ReactPhysics3D simulates dislodged props against cars, the ground, walls and other props. The vehicle integrator handles collisions between active cars. Tyre marks are tiled on disk. Mission loading resets moved objects and marks after resolving the destination city. |
| [Audio](../src_rebuild/enhancements/audio) | District sounds, speech cues, passing air and friction sources. The driver-seat view attenuates street sounds and softens the player’s engine, tyres and bodywork over six simulation ticks. Music, radio and interface sounds bypass the cabin filter. Contacts and landings also drive haptic requests. |
| [SDL](../src_rebuild/platform/SDL) and [Quest](../quest/native) | Window or OpenXR session, controllers, head pose, display timing and UI composition. The shared drive frame renders each requested view. |
| [PsyCross](../src_rebuild/PsyCross) | PSX packet interpretation, custom world-space primitives, depth testing, materials and projection. The tree started from upstream PsyCross [e56e4cd](https://github.com/OpenDriver2/PsyCross/tree/e56e4cde1c2b8a15e0d4e38b26cdd9202e0d17e6) and is maintained here. |
| [Profiling](../src_rebuild/enhancements/profiling) | Repeatable routes, CPU/GPU pass timing and individual effect comparisons. [Quest benchmark tools](../quest/tools) |

Advance state that affects gameplay on a simulation tick. Prepare shared interpolated poses and lighting in `BeginDriveFrame`. Cull, project and draw from the current eye in `DrawDriveView`. The ordering is important for replay input, head-tracked parallax and mirrors. [Drive frame](../src_rebuild/enhancements/presentation/drive.cpp) · [Clock checks](../tests/drive_clock_test.cpp)

## Assets and persistence

* Driver 2's LEV files contain the map, roads, cars, texture pages, palettes and placements. `ProcessLumps` dispatches block 1 for environment models, 22 for character motion and 28 for cars. Region streaming supplies the gameplay window. The presentation index also uses the city data beyond that window. [Level loading](../src_rebuild/Game/C/main.c) · [Spooling](../src_rebuild/Game/C/spool.c)
* Missions, movies and dialogue come from the installed discs. Direct playback reads STR and XA sectors. Existing PC installations can also supply converted MJPEG/PCM films. The ship, plane and helicopter use the retail materials `IATUG4`, `AERO` and `CHOPPERCLEAN`/`SIDEHELI`. Driver 1 cities use their own `SPEEDBOAT`, `BOEING` and `HELICOPTER` where the pack has a textured one (Miami, Los Angeles and San Francisco), and scale the Driver 2 airframes to their 375 units a metre. Rotor audio can use the sample in mission 40's bank. [Movie reader](../src_rebuild/enhancements/presentation/disc_movie.cpp) · [Ambient models](../src_rebuild/enhancements/traffic/ambient_models.cpp)
* The Quest APK packages the port's district audio and third-party notices. Original levels, scripts, textures and music come from local imports. Desktop and Android share the WAV assets and credits. [Asset packaging](../quest/app/build.gradle) · [Audio credits](../data/assets/districts/CREDITS.txt)
* On Linux the profile is under `~/.driver2`. On Quest the game uses app storage. Driver 2 writes `progress.dat` and Driver 1 writes `driver1-story.dat` under the profile directory. The enhancement save directory also holds preferences, replays and the per-ride tyre cache. Revisiting a block within one ride preserves tyre marks and displaced objects. Starting or retrying a mission gives the loaded city a fresh scene. [Game saves](../src_rebuild/Game/C/loadsave.c) · [Tyre marks](../src_rebuild/enhancements/physics/tracks.cpp)

## Rendering and simulation constraints

* The local and city passes cover roads, ground, water, walls and roofs together. Connected facade sections fade as groups. The main city view has a 320 m radius in both games. That covers 81,920 world units in Driver 2 and 120,000 in Driver 1. The renderer converts metres using each game’s native scale before selecting visible geometry. The cabin mirrors use a 26-cell scenery radius. The underlying simulation and the 20-slot gameplay vehicle pool stay local. [City index](../src_rebuild/enhancements/render/city.cpp) · [Car pool](../src_rebuild/Game/dr2limits.h)
* The world packet renderer decodes frequently used 4-bit and 8-bit PlayStation page and palette pairs into a bounded GPU texture array. A separate coverage mask distinguishes transparent zero from opaque black. VRAM writes to a page or palette invalidate the decoded layer. Adjacent flat-colour and decoded polygons can share a draw when their blend, clip and stencil states agree. A polygon that can sample outside its decoded page keeps its original palette decoder. The renderer preserves ordering-table order and uploads each list to a fresh buffer store so the GPU can finish the previous draw. The city mesh renderer keeps its own material atlas. [Disc texture cache](../src_rebuild/enhancements/render/disc_texture_cache.cpp) · [Packet renderer](../src_rebuild/PsyCross/src/render/PsyX_render.cpp)
* Both eyes share city-distance selection and the projected light sources of each car. Nearby headlights keep two independent beams. Distant traffic gradually combines them, weighted by lamp damage. Dry city surfaces sample diffuse light at reduced resolution, checking depth and surface normal at silhouettes. The colour textures, geometry, sun shadows and rain highlights retain their original resolution. Static streetlight patches cover level ground. Flickering or damaged fixtures switch their affected patches to live lighting. [City passes](../src_rebuild/enhancements/render/city_gpu.cpp) · [Street lamps](../src_rebuild/enhancements/render/street_lamps.cpp)
* The port gives coplanar road paint and road surfaces consistent depth and diagonals. Alpha-tested foliage casts cutout sun shadows. Car shadow owners prevent self-shadow bands. Round pedestrian shadows retain eye-space depth and test against the completed opaque scene. [GPU passes](../src_rebuild/enhancements/render/city_gpu.cpp) · [Ground shadows](../src_rebuild/Game/C/debris.c)
* Rain uses world-space drops so both eyes see the same storm. Lightning changes the sky and city lighting. Water uses surface types, road heights and shoreline tests, including the different Chicago river/lake heights and the Havana seawall. [Weather](../src_rebuild/enhancements/render/weather.cpp) · [Water and shoreline](../src_rebuild/enhancements/render/scenery.cpp)
* The original car renderer indexes each body mesh by vertex. During a single body draw, PsyCross reuses the GTE projection of a shared vertex and emits its position into the original packet stream for every face. Each eye, vehicle and mirror starts a fresh body draw so camera changes and dents use the current transform and mesh. [Car renderer](../src_rebuild/Game/C/cars.c) · [Projection equivalence test](../tests/indexed_projection_test.cpp)
* Car bodies are lit per pixel from interpolated corner normals, not from the flat normal of each triangle. The port replaces the disc normals, which average every face around a vertex. Corners share a normal only across edges flatter than 80°, and each face counts by its area and corner angle. Large flat panels shade evenly, and highlights roll over the edges of bumpers, boots and bonnets. Square corners and folds stay sharp. The normals are recalculated from the dented mesh, so impact dents change the shading. Sun, local lamps, sky reflections and the paint highlight all use them. [Corner normals](../src_rebuild/enhancements/render/car_normals.cpp) · [Normals test](../tests/car_normals_test.cpp)
* Lamp sockets project onto the outer body triangles and follow damage. Hubcaps interpolate between ticks. The warehouse lorries in Caine's Compound take their pose from the event that owns their collision. Triangular lorries and quadrilateral train meshes share the rigid-mesh renderer. [Car lighting](../src_rebuild/Game/C/cars.c) · [Hubcaps](../src_rebuild/Game/C/denting.c) · [Events](../src_rebuild/Game/C/event.c)
* The repeatable daylight Chicago and dusk Havana routes exercise draw radius, lighting and water. Check both eyes on the headset for occlusion and head movement. [Performance measurement](../quest/README.md#measure-driving-performance)
