# Custom missions (design)

Status: design draft, not implemented.

The port will run new missions written by an agent, in Driver 2 cities and in imported Driver 1 cities. A mission is a Lua script with a declarative header. Its scripts use a world layer that knows nothing about engine limits. When the number of car slots, pedestrian slots, spawn distances or the streamed area grows, existing missions use the extra capacity without any change. Air and water vehicles, crowds of any size and placed objects are part of the design from the start. The original Driver 2 bytecode and the Driver 1 records stay as they are and keep running the original missions. [How the original engines work](mission-scripting.md)

## Decisions

| Question | Decision |
| --- | --- |
| Language | Lua 5.4. One coroutine per mission, plus parallel tasks. A declarative table describes the mission. |
| Integration | A third path beside the Driver 2 bytecode and the Driver 1 runtime. The Driver 2 engine starts it with a bootstrap script, as it starts Driver 1. The new path reuses the engine's timer, messages, end of mission and saving. |
| Cities | All Driver 2 and Driver 1 cities through one API. Each city's rules profile maps the API onto its physics, police rules, damage scale and car bodies. |
| Engine profile | Custom missions run in an extended profile. The original limits exist so that the original missions and their replays behave as on the disc, and a custom mission has nothing to stay compatible with. Car slots, traffic in front of the player, people, police, effects and sound are set for the mission's scale and the platform. The original profile stays exactly as it is for original missions. |
| Limits | Scripts never see slot numbers or engine constants. A world director owns every entity, decides which ones are live and asks the engine for its current capacity at runtime. |
| Scale | Entities have tiers: live, light and dormant. Only live entities use engine slots. The number of light and dormant entities is limited only by memory. |
| Vehicles | Road cars, boats, helicopters, planes, airships and rail vehicles. Boats and aircraft are movers with their own motion models. The interface lets any vehicle take player input later. |
| Determinism | Script and world logic run on the 30 Hz simulation tick. They use integers only and the mission's random generator. A replay stores the mission's identity and content hash. |
| Agent tooling | A map export, a validator and a headless runner are part of the project. They come before the first mission. |

## Goals and non-goals

Goals:

* An agent can write, check and test a mission without playing it.
* One mission API for all cities in both games.
* Missions on a larger scale than the originals: dozens of mission vehicles, hundreds of people, aircraft and boats, and objects placed on the map.
* Replays and Quest performance stay intact.

Not in the first version:

* Importing new 3D models and textures. Missions use the models in the imported packs.
* New voice recordings. Missions use text and the original speech banks.
* Multiplayer missions.
* Player control of boats and aircraft. The interface allows it, and it is the last phase. See [Implementation phases](#implementation-phases).

## Architecture

```
 Mission pack (Lua scripts, manifest, strings, paths)
        │
 Mission API v1 ─ stable, versioned bindings in C++
        │
 Mission runtime ─ coroutines, tasks, waits, errors, determinism guard
        │
 World director ─ entity registry, tiers, budgets, arbitration, dormant simulation
        │
 Backends ─ cars · people · movers · objects · zones and markers · police and traffic
          · street incidents · level events · set pieces · presentation · saves
        │
 Engine ─ Driver 2 core, Driver 1 city rules, enhancements
```

Every backend reports its capacity and limits to the director through one `EngineCapacity` query. No other layer copies an engine constant.

### Entry into the engine

`LoadMission` recognises a custom mission by its number (10000 and above, outside every original range) and installs this bootstrap script, as it does for Driver 1:

```
0x4000023    ; function: CustomMission::step() → 1 when the script completes
0xFFFFFFFD   ; literal −3
0x1000001    ; branch if zero: yield until the next tick
0x1001001    ; SetMissionComplete
0x1001000    ; StopThread
```

The header fields come from the mission table. The Driver 2 engine keeps doing what it already does for both games: the countdown, the game-over delay, pausing during cutscenes, the timer display, messages, the closing message and saving. `SetMissionComplete`, `SetMissionFailed` and `HandleGameOver` gain a custom branch next to the Driver 1 branch. Mission numbers that the engine checks by value (`gCurrentMissionNumber == 11`, `gCurrentMissionNumber - 1U < 40`) never match a custom number.

## Execution model

`CustomMission::step` resumes the script once a tick, at the same point where the Driver 2 threads run. Like those threads, the script does not run during a cutscene, the letterbox before one or the game-over delay.

* **Main coroutine.** The mission body. Returning from it completes the mission.
* **Tasks.** `task(fn)` starts a parallel coroutine, for example a watcher that fails the mission when the target escapes. Tasks end with the mission or with their own function. `race(a, b, ...)` waits for the first of several tasks to finish and cancels the rest.
* **Waits.** `wait(cond)` re-evaluates a condition every tick. `wait_ticks(n)` and `wait_seconds(s)` count ticks. `wait_any(...)` returns the first condition that holds. Each wait also gives the script's handlers a chance to run.
* **Ending.** `complete()` and `fail(text)` end the mission from any task. The engine also fails it for a wrecked car, a drowned player and a timer that runs out, as it does now. Optional `on_fail` and `on_complete` handlers run before the closing message.
* **Errors.** A Lua error, an infinite loop caught by an instruction budget per tick, or a misused API call ends the mission. The message names the file, line and call, the error goes to the log, and the game returns to the menu. The game itself does not crash.

### Determinism

A replay stores only controller input, and on playback the mission logic runs again. The script must therefore produce the same result on every run and on every platform, x86 desktop and ARM Quest:

* The runtime advances only on the simulation tick. Scripts cannot see the presentation frame rate.
* Numbers are integers. Bindings reject floats with an error, so `1.5` cannot enter the simulation by accident. Helpers return integers in city units.
* `math.random`, `os`, `io` and `debug` are not available. `rand(n)` uses a mission generator seeded from the ride seed, which the replay stores.
* The string hash seed is fixed when the Lua state is created. Iterating with `pairs` over keys that are tables or functions depends on memory addresses, so the API offers ordered collections, and the validator warns about such loops.
* Garbage collection does not affect logic, because handles hold no state that a collection could change.

The replay header records the API version, the pack and mission identifiers, and a hash of the mission's files. If the hash differs, the game declines to play the replay and names the mission. The fixed `REPLAY_SAVE_HEADER` has no room for this, so custom-mission replays use a new container version with tagged chunks after the original header. The street-event fields in `reserved2` are unchanged.

## Coordinates, units and cities

| Quantity | Driver 2 cities | Driver 1 cities | API |
| --- | --- | --- | --- |
| Length | 256 units a metre | 375 units a metre | Positions are native city units, as the map export gives them. Lengths can be written as `m(25)`, which converts to city units. |
| Angle | 4096 per turn | 4096 per turn | `deg(90)` or raw units |
| Time | 30 ticks a second | 30 ticks a second | `sec(5)` or ticks |
| Speed | Engine units | Engine units | `kmh(80)` |
| Damage | Varies by car and mission | Durability and multiplier | 0–100 percent of the car's limit |
| Felony | 0–4096 | 0–4096 | 0–100 percent, or a police level of 0–5 |

Positions stay in native units because every map position comes from the export tool, and conversion would lose precision. Lengths and speeds use helpers, so a mission ported to another city does not need new numbers for radii and distances.

### City rules profiles

The API is the same in every city. Each city's profile maps it onto that city's rules:

| API concept | Driver 2 city | Driver 1 city |
| --- | --- | --- |
| `police{...}` | `gMinimumCops`, `maxCopCars`, `gCopDesiredSpeedScale`, `gCopMaxPowerScale`, `gCopData` | `Driver1::PoliceRules` (respawn, increases with felony, battering, roadblocks) |
| Player damage | `MaxPlayerDamage`, `gPlayerDamageFactor` | Durability (default 22,000) and multiplier |
| Car roles: `player`, `civilian`, `police`, `special` | Resident car models of the city | `Driver1::playerBody`, `missionBody`, police body, chassis selection |
| Chase rules | Tail distances 4,000/7,000/12,900/15,900, hit counting | `Driver1::ChaseRange` with squared distances |
| Recorded chases | `CUT<n>.R` takes | `REPLAY.BLK` takes |
| Time and weather | Any combination | Los Angeles is always night. The desert (`CITY_TRAIN`) and the garage have no traffic. |

A mission names car roles or exact model names. The validator checks that the city has the model. Pedestrians in Driver 1 cities come from the Driver 2 donor, as they do now.

## Engine profiles

The port keeps many PS1 limits on purpose. Original missions are tuned against them, and an original replay holds only controller input, so a changed limit can change what happens on playback. The enhancements that lift a limit are options that the replay header records. Busy streets is the existing example: `MAX_CARS` is 26, but its last 6 slots are used only with the option, which also raises `maxCivCars` from 14 to 20, placed pedestrians from 30 to 40, the traffic range from 24,000 to 26,000 units and the spawn ring from ×8 to ×11.

A custom mission is not bound by any of this. It loads in the **extended profile**, where limits follow the mission's needs and the platform's capacity instead of the PS1's memory.

| Limit | Original profile | Extended profile | Where |
| --- | --- | --- | --- |
| Car slots | 20, or 26 with busy streets | Sized for the platform, measured on Quest. Target 48–64. | `MAX_CARS`, `car_data` |
| Civilian cars | 14, or 20 | What remains of the slots after the mission's essential and scripted cars | `maxCivCars` |
| Traffic placement | A ring around the player: 44 directions at ×8 or ×11, removed beyond 24,000 or 26,000 units | Biased ahead along the predicted route at the edge of the live ring, removed sooner behind the player. More traffic where the player is going. | `PingInCivCar`, `QuestAppearance::trafficRange` |
| People | 30 or 40 placed, a pool of 70 | A larger live pool and light crowds without a fixed limit | `MAX_PLACED_PEDS`, `MAX_PEDESTRIANS` |
| Police | `maxCopCars` up to 4, where 4 has special meaning. One roadblock at a time. Missions checked by number. | Limited only by slots. Several roadblocks. Roles from the dispatcher. | `cop_ai.c`, `Roadblock`, `gCopData` |
| Lead AI cars | 1 (`SecondPlayer`) | Any number | `leadai.c`, `InitPlayer` |
| Chase targets and damage bars | 1 each | Any number | `Mission.ChaseTarget`, `DamageBar` |
| Resident car models | 6 | More, after work on texture pages | `MAX_CAR_RESIDENT_MODELS` |
| Effects | 5 explosions, 5 thrown bombs, 8 smashed objects, 60 debris, 80 smoke particles, 32 dynamic lights, 16 gunfire tracers | Pools with a budget per frame, fire and persistent smoke, armed actors. See [Explosions, smoke and gunfire](#explosions-smoke-and-gunfire). | `dr2limits.h`, `job_fx.c`, `debris.c`, `street_gunfire.cpp` |
| Sound | 16 channels | A mixer with priorities and more voices | `MAX_SFX_CHANNELS` |
| Replays | 16 streams, 60 cameras, 400 pings in a fixed header | The custom-mission container without fixed arrays | `REPLAY_SAVE_HEADER` |
| Streamed area | Four regions | Unchanged at first, larger later if memory allows | `regions_unpacked` |

Smart traffic and busy streets are not player options in a custom mission. The extended profile includes their behaviour, and the mission header chooses the traffic style: `traffic = "smart"` or `"original"`. A mission therefore always runs with the traffic it was tested with.

### How profiles are applied

* `EngineProfile` is chosen when a mission loads: original for the Driver 2 bytecode, Driver 1 records and Take a Ride, original with the player's options where they apply, extended for custom missions. The replay stores the profile, so playback uses the same one.
* The extended profile has a platform cap for desktop and for Quest. The mission header can request lower values, for example fewer police in an opening mission, but not values above the cap.
* Arrays are sized at compile time for the largest profile, and the active limit is a runtime value, as busy streets already works. In the original profile the engine must behave exactly as it does now. Code that chooses slots by scanning the whole array, such as the cop code that scans downwards from `car_data[MAX_CARS-1]`, must scan up to the active limit. Otherwise a cop takes a different slot and original replays diverge.
* Each lifted limit gets a regression check: recorded original missions replay to the same result before and after the change.
* Checks by mission number (`gCurrentMissionNumber == 24`) never match custom missions, so original exceptions do not leak into them.
* `EngineCapacity` reports the active profile's values, so the director and the validator use them without knowing which profile is active.

## World director

The director owns every entity a mission creates and every ambient entity it has to make room for. Scripts hold opaque handles, never slot numbers, so engine changes cannot break them.

### Entity states

```
declared → dormant ⇄ light ⇄ live → gone
```

| State | Meaning | Cost |
| --- | --- | --- |
| Dormant | Data only: position, route, behaviour, state of the mission logic. It moves along an abstract route at a low update rate. | Memory |
| Light | Visible and moving with simplified rules. People use crowd animation and vehicles follow their path. There is no full physics or AI. | Rendering, little simulation |
| Live | A full engine object: `CAR_DATA`, `PEDESTRIAN`, a mover with collision. | An engine slot |
| Gone | Destroyed, despawned or completed. The handle remains valid and reports why. | None |

Mission logic sees the same queries in every state: `pos`, `distance`, `alive`, `damage`. A chase target that escapes beyond the streamed area becomes dormant and keeps moving along its route, so the mission can still tell how far ahead it is. When the player catches up, the director makes it live again on the road at its computed position.

### Capacity at runtime

`EngineCapacity` reports the current limits on every tick:

| Field | Source today |
| --- | --- |
| Car slots | The profile's active limit (today `MAX_CARS` is 26: 20 original, 6 for busy streets), minus players and reserved slots |
| Live people | `MAX_PEDESTRIANS` (70), currently a static array in `pedest.c` |
| Traffic range | `QuestAppearance::trafficRange` (24,000 or 26,000 units) |
| Spawn ring | `PingInCivCar` multipliers, wider with busy streets |
| Streamed area | Four unpacked regions of 65,536 units (`regions_unpacked`) |
| Physics radius of props | 80 m |
| Movers, objects, light people | Pool sizes of the new backends |

The director never stores these values. If `MAX_CARS` becomes 64 or the traffic range doubles, the next mission gets more live cars and a wider live ring. The same applies to a Quest performance profile that lowers the limits. An engine limit that is not yet a runtime value, for example the static pedestrian array, is converted when its backend is built.

### Priority and arbitration

Every entity has a priority class:

1. **Essential.** The mission cannot continue without it: a target, a car the player must reach, a VIP. The director never despawns an essential entity to free a slot. When it needs a slot, it evicts the farthest entity of a lower class. This generalises `missionCar`, `Driver1Story::protectedCar`, `freeTrafficSlot` and `reservedSlots`.
2. **Scripted.** Background placed by the mission, such as parked cars, extras and a convoy's tail. These can become light or dormant when slots run short.
3. **Ambient.** Traffic, street incidents, crowds and street population. They give up their slots first.

A mission declares its peak number of essential entities in its header. The validator compares it with the smallest platform cap of the extended profile, which is Quest's. A mission that cannot run on that cap is rejected before anyone plays it. Within a class, the director makes the nearest entities live first, and entities in view first. It does not create live entities in view. New ones appear beyond the near ring and inside the live ring.

### Engine work for the director

* Car identifiers are `char` in `PLAYER`, `PING_PACKET` and other structures. Handles hide them, and the limit of 127 matters only if `MAX_CARS` exceeds it.
* `PingOutCar`, cop respawn and traffic housekeeping call the director before removing a car.
* `PEDESTRIAN pedestrians[MAX_PEDESTRIANS]` becomes a pool sized at startup.
* Region streaming notifies the director, so that placed objects and dormant entities materialise when their region unpacks.

## Vehicles

| Kind | Implementation | Existing code to build on |
| --- | --- | --- |
| Road car | `CAR_DATA` with the city's physics, under player, civilian, police, lead or scripted control | Car targets, `CreateStationaryCivCar`, lead AI, Driver 1 chase playback |
| Boat | Mover with a water motion model: speed, turning, heave and pitch on waves, wake and spray | Havana and Rio ferries and boat offsets in `event.c`, the Driver 1 speedboat in `events.cpp`, ambient launches in `ambient_traffic.cpp` |
| Helicopter | Mover with a flight model: vertical speed by height band, bank in turns, pitch with speed, a rotor | Driver 2 `Helicopter` in `event.c`, the Driver 1 helicopter (climb bands, speed from height, rotor), the police and civilian helicopters in `helicopter.cpp` |
| Plane | Mover: take-off and landing runs, climbing and descending flight paths, banked turns | Driver 1 `BOEING` descent and climb flags, ambient planes in `ambient_traffic.cpp` |
| Airship | Mover: slow banked turns and swaying | Driver 1 blimp |
| Rail | Mover on a fixed track, collision registered with the simulation | Driver 1 monorail and streetcars, Driver 2 trains |

**Two tiers of movers.** The port already flies and sails vehicles in the presentation layer. The police helicopter tracks the player with a searchlight when felony is above 90% during a pursuit. Civilian helicopters, planes and launches pass over the city. They step on the game tick but keep their state in floats and affect nothing in the simulation, so they are light movers. A mission mover that cars can hit, that carries cars or whose position decides an outcome is a live mover. Its state is in integers on the simulation tick, and it registers collision. The director promotes a light mover to live and demotes it as it does other entities. [Helicopters](../src_rebuild/enhancements/traffic/helicopter.cpp) · [Ambient boats and planes](../src_rebuild/enhancements/traffic/ambient_traffic.cpp)

**Movers.** A mover is a kinematic body with a motion model and a behaviour. Behaviours include following a path, following an entity at an offset, orbiting a point, hovering, landing, taking off, docking and fleeing. Paths are Catmull–Rom splines in city units, as Driver 1 flybys use. A mover registers its model's collision with the car simulation, as the streetcars do with `writeTramColliders`, so cars hit it and can drive onto it. Entities can be attached to a mover, for example cars on a ferry or people in a helicopter. This generalises `carsOnBoat` and `BoatOffset`.

**Controllers.** Every vehicle has a controller slot: AI behaviour, recorded input or player input. Road cars already work this way. Movers get the same interface from the start, so player control of a boat or helicopter later needs an input mapping and tuning, and no change to the API or to missions.

**Map constraints.** The map export marks water. Deep water is surfaces −23 and −26 in Driver 2, and Driver 1 needs the equivalent from its surface data. It also gives a height grid of buildings. The validator checks that boat paths stay on water and that flight paths clear buildings. The camera code already handles targets far away; a departing helicopter beyond 46,341 units used to overflow it.

**Models.** A city has only some vehicle models. Driver 1's `HELICOPTER` exists in San Francisco, and `BOEING` in Miami and Los Angeles. Ambient traffic already borrows across games for drawing: `QuestAppendTrafficModels` adds the Driver 2 plane, launch and helicopters from the player's disc to reserved slots of the city mesh, and Driver 1 cities scale them to 375 units a metre. The asset registry extends this to every model of every imported pack. Borrowed models need collision boxes and, for cars, damage zones before they can be live. [Ambient models](../src_rebuild/enhancements/traffic/ambient_models.cpp)

## People

| Tier | What it is | Limit |
| --- | --- | --- |
| Live | A full `PEDESTRIAN`: AI, animation, collision, entering and leaving cars, being hit | Live pool from `EngineCapacity` |
| Light | A crowd agent: position, heading, animation phase and a simple behaviour (walk a path, gather, flee, idle, cheer). Drawn by the actor renderer in batches. No collision with other agents. | Rendering budget a frame |
| Dormant | A group description: area, count, roles, seed. Agents are generated deterministically when the area comes into view. | Memory |

"Unlimited" means the data has no limit. A mission can declare 2,000 spectators along a race route. The renderer draws as many as the frame budget allows at Quest's 72 FPS, nearest first, and simplifies distant ones. When a car hits a light agent, the director promotes it to live if a slot is free. Otherwise the agent plays a knockdown animation in the crowd.

Roles include civilian, police officer, gang member (armed, using `street_gunfire`), driver, passenger, VIP and worker (using `street_jobs`). Behaviours include idle, walk a route, follow, flee, enter or leave a car, talk (`QuestTalkGesture`), work and perform a scripted scene. Driver 1 scene actors become one use of these behaviours.

## Objects

| Kind | Behaviour | Existing code |
| --- | --- | --- |
| Static | A model placed into the region's object lists with simulation-side collision. It persists for the mission and reappears when its region streams in again. | Cell objects, `Driver1` scenery collision |
| Mission object | A static object with state: a barrier that opens, a destructible obstacle, a pickup, a bomb | Roadblocks, garage door, smashable objects |
| Decoration | A rigid body in the props scene. Cars push it, but it never changes car physics or mission logic. | `QuestPlaceRoadCone`, `QuestPlaceEventCrate`, `props.cpp` |
| Removal | Hides or moves an original map object for the mission | `questMovedPropSlots` |

Prop physics runs on the presentation side, and cars affect props in one direction only. Anything that decides an outcome must therefore be a static or mission object with simulation-side collision. Objects are indexed by region. A mission can place any number, and only objects in unpacked regions are instantiated.

## Zones, markers and objectives

**Zones.** A zone is a circle, box, polygon or corridor along a route, with an optional height range. Conditions can require a car or foot, a speed below a limit, no police in pursuit, a time window, or an entity inside rather than the player. Zones generalise Driver 2 point targets and Driver 1 destinations. Their number is not limited by the 16 `MS_TARGET` records.

**Markers.** A marker shows an entity or zone in a chosen style: a map blip, a beam of light in the world for VR, an arrow, or a damage or proximity bar. Markers are separate from zones, so the mission decides what the player sees.

**Objectives** are library functions in Lua built on these primitives, so an agent can read and change them: `reach`, `chase`, `tail`, `steal`, `lose_police`, `damage`, `destroy`, `survive`, `collect`, `escort`, `deliver`. Presets reproduce the original rules: Driver 2 tail distances and hit counting, and Driver 1 `ChaseRange` and destination conditions.

## Police, traffic and the ambient world

* `police{level, min, max, speed, power, roadblocks, immortal, respawn}` uses normalised values and maps them through the city profile.
* `traffic{density, clear_area, pause}` thins out or pauses traffic around a scene. The director uses it to free slots for essential entities.
* The mission header chooses the traffic style. Player options for smart traffic and busy streets do not apply to custom missions. See [Engine profiles](#engine-profiles).
* Street incidents: `incidents.pause()`, and starting a specific incident at a place with `incident("accident", where)`. The incident code already has the entry points `startIncident`, `startAlleyShootout`, `beginTrafficStop` and `parkCar`. Incidents started by a mission draw from the mission's random generator, so replays repeat them.
* Level events: wrappers for each city's `TriggerEvent` events (bridges, ferries, trains, detonators) and the Driver 1 event vehicles.

## Set pieces and chase scenes

The goal is chases that feel like the ones in films: a train crossing in front of the bonnet, a bridge rising as the player arrives, a helicopter's searchlight sweeping the street, twenty police cars closing from three sides. In VR the camera cannot cut away or take control while the player drives, because that causes motion sickness. The spectacle has to happen around the player, in view and at the right moment. Camera work is limited to cutscenes and to replays, where cuts do no harm.

### Arrival triggers

`when_arriving(place, sec(3), fn)` runs `fn` when the player is expected at `place` in three seconds. The prediction uses the player's speed and the likely route on the road graph, and it is re-evaluated every tick. A lorry pulls out of the side street, a crane drops its load or a train reaches the crossing as the player arrives, whether the player drives fast or slow. Without this, a staged event fires too early or too late for most drivers. Related queries: `eta(place)`, `heading_towards(place)` and `route_ahead(n)`, the next road segments the player will probably take.

### Level events under script control

Today a mission starts a level event, and the event runs its own programme. Set pieces need control over the event's phase and speed: raise a Chicago bridge when the player is a few seconds away, hold a train or let it go so that it reaches the crossing at the same time as the player, move a ferry off the quay as the target drives on. The wrappers expose `start`, `phase`, `speed`, `hold` and `release` for each event in `event.c` and for the Driver 1 event vehicles.

### Scenes and what they need

| Scene | What exists | Limit today | Way through |
| --- | --- | --- | --- |
| A great police chase: 20+ cars, roadblocks ahead, a helicopter overhead | Ramming, one roadblock at a time (`Roadblock`), felony, a police helicopter with a searchlight above 90% felony | In the original profile `maxCopCars` is at most 4. Police cars do not coordinate and all follow from behind. The helicopter is presentation only and does not inform the police. | The extended profile lifts the cap, and a police dispatcher coordinates the cars. See [Police dispatcher](#police-dispatcher). |
| Losing the helicopter under a bridge, in a tunnel or a car park | The helicopter's searchlight already traces building walls | Nothing uses cover in the game logic | A cover query from the building and deck heights in the immutable city index (`QuestBuildingHides`, `QuestRoadDeck`). Out of sight for long enough, the helicopter loses the player and the police search the last known position. |
| Racing a train to a crossing | Chicago trains, Driver 1 monorail and streetcars | The mission cannot control the train's phase or speed | Level events under script control, plus an arrival trigger |
| Jumping a rising bridge | Chicago bridges, events with moving geometry | The bridge rises on its own schedule | Raise the bridge from an arrival trigger. One of the cheapest spectacular scenes. |
| Convoy with an armoured van | Lead AI, car targets | One lead AI car (`SecondPlayer`). Six resident car models (`MAX_CAR_RESIDENT_MODELS`) run out with a van, escorts, police, traffic and the player. One chase target and one damage bar. | Any number of lead AI cars, formation driving, several targets and bars at once. More resident models: the PS1 limit was memory, and the port can lift it with work on texture pages. |
| Driving into a moving lorry | Cars on ferries (`carsOnBoat`, `OnBoat`) | Ground height comes only from the static surfaces of the map. Placed objects are walls that cars cannot drive on. | Moving platforms and ramps. See [Platforms and ramps](#platforms-and-ramps). |
| A helicopter attacking a car | Driver 2 helicopter with a damage model (`CHOPPERCLEAN`, `CHOPPERDAM`), cars that throw bombs | Bound to one mission | A live mover with pursue, attack run and drop behaviours, and the cover query |
| Chasing a boat along the embankment | Ferries, the Driver 1 speedboat, ambient launches | Boats follow fixed routes | Live movers on water with a flee behaviour, and water in the map export |
| A pile-up, explosions, a market stall flying apart | Explosions, smashed objects, debris, smoke, prop physics | PS1 limits: 5 explosions, 8 smashed objects, 60 debris, 80 smoke, 32 dynamic lights, 16 sound channels | Pools sized from the capacity profile with a budget per frame. A sound mixer with priorities, because 16 channels run out first in a large scene. |
| Into a tunnel, out in another car | Tanner leaves his car and steals another. The police track whether they can see the player (`CopsCanSeePlayer`) and keep the last known position (`lastKnownPosition`). | Nothing describes the wanted car, so a change of car means nothing to the police. The helicopter does not count as a viewer. | A wanted model. See [Police dispatcher](#police-dispatcher). |

### Police dispatcher

A dispatcher above the existing police AI gives cars roles on the road graph:

* **Chasers** follow the player, as police do now.
* **Interceptors** drive to a junction on the player's predicted route and arrive first.
* **Roadblocks** are set up ahead on the predicted route, more than one at a time.
* **Boxing in**: several cars try to surround a slow player.
* **Spotter**: the police helicopter reports the player's position while it can see the player.

The dispatcher keeps a **wanted model**. The police AI already knows whether a unit can see the player and keeps the last known position. The model adds a description of the player's car and counts the helicopter as a viewer. When no unit sees the player (cover query, distance), the description stays and the position ages. Police search around the last known position. A different car is not recognised until it does something that draws attention. The helicopter's tracking moves into the simulation for this, in integers, so that seeing and losing the player are deterministic. Its drawing stays in the presentation layer. The car count comes from the director, so a bigger `MAX_CARS` means a bigger chase. The same dispatcher serves [Patrol mode](patrol-mode.md) with the player on the police side.

### Explosions, smoke and gunfire

| Effect | What exists | Limit today | Extended profile |
| --- | --- | --- | --- |
| Explosions | `AddExplosion` with `LITTLE_BANG`, `BIG_BANG` and `HEY_MOMMA`, the largest of which can kill Tanner. `ExplosionCollisionCheck` pushes and damages cars. Thrown bombs, the detonator car and bomb timers. | A pool of 5 `EXOBJECT`s. When all 5 are active, `AddExplosion` writes one element past the array. | A pool from the capacity profile. Chains: a car destroyed by an explosion can explode itself. Explosive mission objects, such as barrels, gas cylinders and a fuel tanker. Set-piece explosions from arrival triggers. |
| Smoke | `Setup_Smoke` with wind drift: tyre smoke, exhaust, smoke from damaged cars | 80 particles shared by every source | Larger pools, persistent smoke columns visible from far away (a target marker that suits VR), burning wrecks, smoke screens |
| Fire | None as a separate effect | — | Fire emitters with a lifetime that produce smoke and light: burning wrecks, a burning building front, a fuel spill that ignites |
| Gunfire | Officers at roadblocks shoot at the player's car within 22 m, and a hit damages a panel through `ApplyDamage`. Actors in the alley shootout fire shots that do no damage. Shots stop at building walls and car boxes, with tracers, sparks and positional reports. | 16 tracers. The hit test uses floats and a float wall trace, and the roadblock fire is phased by `FrameCnt`. | Armed actors: gang members, police, guards, a helicopter gunner, shooting from a car. Behaviours: take cover behind cars and corners, fire at a target (the player's car, another car, an actor), suppress, flee. |

* **Deciding outcomes.** An explosion's damage and a shot that hits change the car's damage, so they run on the simulation tick with integer traces. Spread and hit chance come from the mission's random generator. Hit chance depends on distance, the target's speed and cover. Tracers, sparks, flashes and smoke stay in the presentation layer. The existing roadblock fire moves to the integer trace in the extended profile and stays as it is in the original profile.
* **Cover and visibility.** Smoke screens count in the cover query, so the police and gunmen lose sight of the player in smoke, as in films.
* **Damage.** Explosions and shots damage car panels, as collisions do now. Shooting at tyres is not part of this design.
* **The overflow.** The extended profile replaces the fixed array with a pool. The original profile gets a bounds check that drops the sixth explosion. This changes behaviour only where the original wrote past the array.
* **Sound.** Explosions and gunshots have high priority in the mixer, so that a firefight does not silence the engine and the speech.
* **VR comfort.** Flashes have a brightness limit, and the camera does not shake the player's head. The impact comes from sound, light, debris and the car's own physics.
* **The player's weapons.** The originals give Tanner no weapon, and this design adds none. Whether the player should shoot is an open question.

### Platforms and ramps

* **Moving platforms.** A live mover can expose a drivable deck: a lorry's trailer, a car transporter, a ferry, a train's flat wagon. Wheel contacts query the deck as they query the ground, and the car on it moves with the platform. This generalises `OnBoat` and `BoatOffset` to any mover.
* **Ramps.** A placed ramp writes its surface into the height data of its cells as well as adding collision, so wheels climb it. The Driver 1 ground grid and the Driver 2 road surfaces both need this, and the change has to survive region streaming.
* Jumps already work on the existing terrain. Ramps and platforms make them possible where the mission needs them.

### Film techniques that suit VR

1. **Slow motion without breaking replays.** The simulation keeps its 30 Hz ticks, and presentation already interpolates between them (`drive_clock`). A short slow-down at the top of a jump only stretches presentation time, so determinism is unaffected. It slows the controls too, so it is used briefly.
2. **Music intensity.** The XM modules already have pursuit positions. The mission can raise and lower the intensity.
3. **Radio chatter.** `CopSay` lines from the dispatcher: "suspect heading north", "roadblock on Fifth".
4. **The film of the chase.** A replay holds only controller input and plays back deterministically, and Driver 2 has an automatic replay director (`DoAutoDirect`). After the mission the game can show the chase with cuts and fly-pasts, where cuts do no harm. This gives the film feeling that VR cannot give while driving, at little cost.
5. **Recorded runaways.** Driver 2 chases are recorded drives by a human, which is why they look like films. The agent cannot drive, but the user can record a runaway's drive for a new mission, and the autopilot can record a draft. The format and recorder exist (`CUT<n>_N.R`, `CUTSCENE_RECORDER`).

### Limits that stay hard

* **Static city geometry.** New roads, rooftops and multi-storey car parks need new surfaces in the map data. Ramps and platforms are feasible, new districts are not.
* **The streamed area.** Physics exists only in the four unpacked regions around the player. A chase across the whole city works, but whatever is far away is dormant on the road graph. A larger area costs Quest memory and processor time.
* **Quest processor time at 72 FPS.** Car-to-car collision tests bounding boxes in pairs. That is cheap for 26 cars and acceptable up to about 64, beyond which it needs a spatial grid. Crowds and effects reach the rendering limit before the simulation limit.
* **VR comfort.** The camera never takes over during control. Film shots belong to cutscenes and replays.

## Presentation

* Text messages with priority, the timer, damage and proximity bars.
* Speech from the original banks: Driver 2 mission speech, `CopSay`, Driver 1 `VOICES.BLK`. Music cues from the city's modules.
* Scripted camera shots: eye and target splines, following an entity at an offset, looking at a point, cuts and moves. They combine the director's playback cameras and the Driver 1 scene camera.
* Scenes: actors and a camera, with a letterbox. Skipping fast-forwards the simulation, as it already does, so every scene is driven by the simulation and stays consistent after a skip.
* Flybys from splines, and disc films between missions.

## Campaigns and saves

A pack's manifest can define a campaign as a graph of nodes: mission, film, choice of jobs, branch on a flag, branch on the last result, end. This is the structure of `MLADDER.PSX`, written in Lua. Progress is saved per pack in the profile directory, written atomically as `driver1-story.dat` is. Missions can carry state to the next one: the player car and its condition (as Driver 1 opcodes 88 and 89 do), tracked targets and a small key-value store.

## Mission packs

```
MISSIONS/<pack>/pack.lua          -- id, api version, title, author, campaign
MISSIONS/<pack>/<mission>.lua     -- one mission
MISSIONS/<pack>/text/<lang>.lua   -- strings by key
MISSIONS/<pack>/paths/*.lua       -- routes, flight paths, camera splines
```

Packs live in the data directory on desktop and on Quest. The menu lists installed packs.

```lua
-- Illustrative: positions and place names come from the map export.
mission {
  id = "harbour_run", title = "Harbour Run",
  city = "havana", time = "dusk", weather = "clear",
  start = { x = 315200, z = 130100, heading = deg(90) },
  player = { car = "player" },
  essential = 3,                       -- peak essential entities, checked by the validator
  traffic = "smart",                   -- traffic style of the extended profile
}

local boat   = boat{ model = "ferry", path = paths.harbour_loop, speed = kmh(25) }
local dealer = car{ role = "civilian", at = places.warehouse_gate, essential = true }
local guards = crowd{ area = places.warehouse_yard, count = 12, role = "gang" }

message(text.find_dealer, 4)
timer.countdown(sec(150))
wait(near(dealer, m(40)))

dealer:drive{ to = places.ferry_ramp, style = "flee" }
police{ level = 2 }
local caught = race(
  function() wait(damaged(dealer, 100)) end,
  function() wait(attached(dealer, boat)) ; fail(text.he_got_away) end)

helicopter{ model = "police", follow = dealer, height = m(60) }
reach(places.drop_point, { in_car = true, no_police = true })
complete()
```

## Agent tooling

An agent cannot play the game, so these tools are its eyes. They come before the first mission.

1. **Map export.** `--export-map <city> <file>` writes the road graph (centre lines, lanes, widths, directions, junctions), footpaths, water, ground and building heights, safe spawn points and named places in API units. Named places are curated per city, for example `places.warehouse_gate`, and generated ones (junction names from the streets) supplement them. The road query code already answers most of these questions.
2. **Validator.** `--check-mission <pack>/<mission>` checks syntax, the API version and every reference. It checks that positions lie on a road, footpath or water as their use requires, and that destinations can be reached on the road graph. It also checks essential budgets against the Quest cap of the extended profile, model availability in the city, and the determinism rules.
3. **Headless runner.** `--headless --mission <pack>/<mission> --bot <policy> --ticks <n> --log <file>` runs the simulation without a window or audio. Bots include an autopilot that drives the player car towards the current objective using the road graph and the lead AI, a recorded input file, and idling. The log is JSON lines: objectives started and finished, failures, entities created, promoted, demoted and removed, budget pressure, and the final result with times.
4. **Screenshots.** An optional mode renders chosen ticks to images for visual checks of scenes and placement.
5. **Tests.** Unit tests cover director arbitration and capacity changes. A determinism test runs each sample mission twice with the same inputs and compares the log hashes. The comparison between x86 and Quest ARM runs in CI or before a release.

## Implementation phases

1. **Tools.** Map export and the headless runner with the autopilot, for one city per game.
2. **Runtime.** Embed Lua, add the bootstrap, the determinism guard and error reporting. A minimal API: cars, zones, markers, messages, timer, police, complete and fail. One test mission in a Driver 2 city and one in a Driver 1 city, both passing in the headless runner.
3. **Director for cars.** `EngineCapacity`, tiers, priority classes, eviction, dormant cars on the road graph, the essential budget in the validator.
4. **People.** Live pool sized at runtime, light crowd agents with batched drawing, dormant groups, promotion on impact.
5. **Objects.** Static and mission objects with collision, persisting through region streaming.
6. **Set pieces.** Arrival triggers, route prediction and script control of level events: bridges, trains, ferries.
7. **Movers.** Helicopter, boat, plane and airship as live AI actors, promotion from the existing light movers, collision registration, attachment, moving platforms.
8. **Ramps and effects.** Placed ramps in the height data. Explosion, smoke and fire pools from the capacity profile, explosive objects, armed actors with integer gunfire, a sound mixer with priorities.
9. **Police dispatcher.** Roles, roadblocks ahead, the wanted model, the cover query, the helicopter as a spotter in the simulation, several lead AI cars and targets, more resident car models.
10. **Presentation.** Camera shots, scenes, speech, music intensity, slow motion, the film of the chase after the mission.
11. **Campaigns and saves.** Then Patrol mode is built on this API. [Patrol mode](patrol-mode.md)
12. **Player control of movers.** Input mapping and tuning for boats and helicopters.

Each phase ends with its sample missions passing in the headless runner and a short drive on Quest at 72 FPS.

## Risks and open questions

* **Quest performance.** Hundreds of people and many vehicles cost rendering and simulation time. Every tier has a frame budget in the capacity profile, and the director lowers detail before the frame rate drops.
* **The streamed area.** Physics and collision exist only in unpacked regions. Far entities are dormant by design, and a mission must not depend on physics far from the player.
* **Determinism of cover, prediction and gunfire.** The cover query, route prediction, explosion damage and shot hits decide outcomes, so they must use integers on the simulation tick, unlike the presentation helpers they start from.
* **Models across packs.** Drawing borrowed models already works for ambient traffic. Collision and damage zones for borrowed live models are to be built in phase 7.
* **Lua determinism across platforms.** Integer-only bindings and a fixed hash seed cover the known cases. The cross-platform log comparison confirms it.
* **Behaviour of original missions.** The new path must not change the original missions. Regression checks replay recorded original missions and compare them before and after each phase.
* **The original profile must not move.** Lifting a limit for the extended profile must leave the original profile identical. Regression replays of original missions guard every such change.
* **Quest caps for the extended profile.** The car, people and effect caps for Quest are measured, not guessed, and the validator uses them.
