# Street population, props and replay events

The city simulation builds on the installed map. It identifies storefronts, working yards, parks and shoreline, checks support and clearance, then places props, pedestrian activities and occasional traffic scenes. The player's main-menu options apply to fresh rides in both games. For a recorded ride, the replay tag determines which incidents can run and whether playback restores the recorded density and frequency. [Player settings](enhancements.md#player-settings)

## Population controls

| Configuration key | 0 | 100 (default) | 200 |
| --- | --- | --- | --- |
| `treeVariation` | Original dimensions and colours. Crossed crowns and wind remain. | Height varies up to ±8%, or ±15% on grass. About half the crowns get a colour variant. | Up to ±16% and ±30% respectively. All crowns receive a colour variant. |
| `streetDensity` | Disc objects and pedestrian activity sites remain. | One street furniture placement pass, up to 16 small objects and birds per block. | Two passes and up to 32 small objects per block. |
| `eventFrequency` | Disables random incidents and impact witnesses. | Normal first-attempt, repeat and search delays. | Roughly halves waiting intervals. Scene durations stay the same. |

Fractional density distributes placement attempts between blocks. At 50%, about half receive a furniture pass. Every item still needs a model and suitable support. A scheduled incident can wait for a free actor or an appropriate stretch of road. [Tuning and intervals](../src_rebuild/enhancements/city/street_population.h)

![Chicago at Grant Park with tree variation at 0% and 200%](images/tree-variation.png)

## From map material to street activity

The street scanner maintains a 9 × 9 grid. Each block spans 3,072 world units per side, or 12 m in Driver 2 and about 8.2 m in Driver 1. The grid follows the player while interactive events are enabled and follows the camera otherwise. As blocks enter the grid, the scanner checks their resident map objects. Named materials identify features, for example Chicago shop glass `WPCAFE`, Havana warehouse `WAREB1Z`, Las Vegas casino entrance `MBAYENT` and Rio sand `NSAND2`. The level resolves texture names to page and palette indices at ride start. Imported maps supply their own road and material classifications. [Street scanner](../src_rebuild/enhancements/city/streets.cpp)

`placeActivities` chooses a suitable job and position. A fisherman needs a shore, a porter a yard, and a photographer a park or landmark. Conversations need two standing positions and a clear path between them. The generator samples height and support along short paths. A newly visible visitor can start at the work site with a seeded animation phase. Props and hand poses belong to street jobs. Joint interpolation and body proportions belong to the actor renderer. [Jobs and poses](../src_rebuild/enhancements/city/street_jobs.cpp) · [Body renderer](../src_rebuild/enhancements/actors/civilian_body.cpp)

`furnishBlock` looks for storefront pavement for bins, industrial areas and alleys for crates. It tests the support height at four edges and checks walls, other furniture and access to activity sites. It obtains resolved model indices for `BIN_TASTIC`, `BOX_TASTIC`, `BARREL_TASTIC` and `BARREL1_TASTIC` from the level's breakable-object table. The original model-name buffer can be reused during level loading. [Breakable objects](../src_rebuild/Game/C/objanim.c)

A tree variant is stable for the city, model and coordinates. Near trees, the city mesh and sun-shadow passes share height, width, lean and wind response. Chicago's broad `TREE02` model receives tree treatment from its material even though its disc mesh lacks the tree flag. [Tree variants](../src_rebuild/enhancements/city/tree_variation.cpp) · [Near scenery](../src_rebuild/enhancements/render/scenery.cpp)

## Traffic incidents and displaced props

The scheduler shuffles eligible event kinds, starts one scene and waits for completion. `street_events.cpp` owns NPC chases, reckless drivers who accelerate through junctions, crossing pedestrians, illegal parking and van unloading. `street_incidents.cpp` handles spills, collisions, taxis, parallel parking, breakdowns and roadworks. Each scene acquires its actors, advances through its stages and releases participants. [Site and ownership rules](../src_rebuild/enhancements/city/street_event_site.h) · [Scheduler](../src_rebuild/enhancements/city/street_events.cpp) · [Incidents](../src_rebuild/enhancements/city/street_incidents.cpp)

At night, two pedestrians can exchange shots in a marked alley or a walkable passage between buildings, then run in opposite directions. Police at a roadblock can also fire on the player's car. Shots stop at the first wall or vehicle, and roadblock hits use the city's existing car damage rules. Roadblock fire is independent of the random event frequency. [Street gunfire](../src_rebuild/enhancements/city/street_gunfire.cpp)

A patrol that catches a slowing suspect stops both cars. An officer steps out, approaches the driver's window and returns to the patrol car. If the suspect escapes, the pursuit ends. Moving vehicles rejoin a legal traffic lane, including at junction exits.

The engine has 26 gameplay car slots. Story events exclude reserved slots, the player, and mission targets. Spawning a parked vehicle also checks outstanding mission car requests, civilian limits and the scripted cars' projected movement over the next second. Distant traffic travels along roads and across intersections without consuming gameplay slots. [Along-street routes](../src_rebuild/enhancements/traffic/avenue_traffic.cpp) · [Crossing routes](../src_rebuild/enhancements/traffic/cross_traffic.cpp)

**Busy streets** raises the civilian car limit from 14 to 20 and the pedestrian limit from 30 to 40. It is off by default. The engine looks for a road at the entry radius, then places the car on a lane, so the actual distance varies. In Driver 1 and in Driver 2 with Busy streets enabled, the engine skips placements beyond the removal radius. The car fades out over the last 14 m before removal.

| Game | Busy streets | Entry radius | Removal radius |
| --- | --- | ---: | ---: |
| Driver 1 | Off | 76 m | 108 m |
| Driver 1 | On | 104.5 m | 117 m |
| Driver 2 | Off | 64 m | 93.75 m |
| Driver 2 | On | 88 m | 101.56 m |

Driver 1 uses 375 units per metre. Its original entry and removal radii span 19 and 27 road cells of 1,500 units each. Busy streets applies the same multipliers as in Driver 2 (11/8 for entry and 13/12 for removal). Beyond the active map regions, cars use the road and height data cached with the level. Driver 2 uses 256 units per metre and rounds each entry coordinate to a 2,048-unit grid. [Distances](../src_rebuild/Game/C/traffic_distances.h) · [Civilian spawning](../src_rebuild/Game/C/civ_ai.c)

In both games, Busy streets moves pedestrian entry from about 50 m to 75 m, seated pedestrian placement from up to 72 m to 92 m, and removal from about 80 m to 96 m. [Pedestrians](../src_rebuild/Game/C/pedest.c)

Police, Caine's limo and recorded chase traffic keep their own spawn rules. Replays use their recorded settings and the current placement rules. This can change the outcome of older Driver 1 replays and Driver 2 replays recorded with Busy streets enabled.

`QuestDislodgeProp` turns a breakable object into a rigid body. The contact position and velocity determine the impulse and torque. Original objects use a region and packed index as their identity because streaming reuses slots. Generated furniture uses position and type. Loose props suspend beyond the 80 m physics radius or outside loaded road surfaces. Litter has a simpler response to wind and passing vehicles. Starting another mission resets the physics scene and its moved-object set. [Contact callback](../src_rebuild/Game/C/debris.c) · [Prop physics](../src_rebuild/enhancements/physics/props.cpp)

## Replay compatibility

The original replay stores controls per game tick. For a ride with interactive events, the port also stores a version tag, random seed and police setting in `REPLAY_SAVE_HEADER::reserved2`. Starting with QEV3, the header also records street density and event frequency. Interactive events follow the recorded player even if the director moves the camera. [Replay loading](../src_rebuild/Game/C/replays.c) · [Metadata encoding](../src_rebuild/enhancements/city/street_population.cpp)

| Tag | Playback behaviour |
| --- | --- |
| Original, untagged | Interactive random incidents disabled |
| `QEV1` | First five event kinds with recorded seed and police setting |
| `QEV2` | All eleven kinds at 100% density and frequency |
| `QEV3` | All eleven kinds with the recorded density and frequency, including zero |
| `QEV4` | Adds police gunfire at roadblocks, traffic stops and nighttime alley shootouts |
| `QEV5` | Ambient police chases yield when the player gains felony |
| `QEV6` | One in four cargo spill candidates proceeds to site selection |
| `QEV7` | Reckless drivers run a junction and rejoin traffic after a collision or after crossing it |
| `QEV8` | Reckless drivers only run junctions where the road continues straight ahead, never a T-junction or dead end |

Fresh rides use QEV8. The desktop CTest suite exercises tree variation, density, intervals and metadata compatibility. [City tuning tests](../tests/city_tuning.cpp)
