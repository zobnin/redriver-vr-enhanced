# Driver for PlayStation — disc formats, import and runtime

The supported US disc boots `SLUS_008.42`. The importer reads `SYSTEM.CNF` first and rejects any other release by name, for example a European `SLES` disc, because every file size, digest and executable offset it checks belongs to a US pressing. It accepts both US pressings and tells them apart by the executable's digest. See [US pressings](#us-pressings). Each city LEV holds geometry, textures, vehicle models, streets and physical surfaces. A separate mission container supplies all cities. The importer keeps coordinates in Driver 1 units, translates the data layout and installs a pack that the shared renderer can read. Driver 1 mission and vehicle code lives in its own runtime. [Importer](../src_rebuild/driver1/import.cpp) · [Runtime](../src_rebuild/driver1/runtime)

## Disc layout

The inspected June 1999 single-track BIN is 747,002,256 bytes. The CUE specifies `MODE2/2352`. ISO 9660's primary volume descriptor is at sector 16. Ordinary files use 2,048 payload bytes starting at byte 24 of each raw sector. The sector numbers below are relative to the start of the track.

| Disc path | First sector | Bytes | Contents |
| --- | ---: | ---: | --- |
| `DRIVER/LEVELS/MIAMI.LEV` | 9254 | 5,036,032 | Miami |
| `DRIVER/LEVELS/FRISCO.LEV` | 2511 | 7,264,256 | San Francisco |
| `DRIVER/LEVELS/LA.LEV` | 6506 | 5,627,904 | Los Angeles |
| `DRIVER/LEVELS/NEWYORK.LEV` | 11713 | 6,854,656 | New York |
| `DRIVER/SOUND/MUSIC.BIN` | 16110 | 886,840 | XM modules and instrument banks |
| `DRIVER/MISSIONS/MISSION.BLK` | 63165 | 70,692 | Mission and driving-game scripts (70,736 in July) |
| `DRIVER/DATA/SKY.BIN` | 208 | 228,988 | City panoramas |
| `DRIVER/DATA/MLADDER.PSX` | 206 | 3,816 | Undercover campaign ladder |
| `DRIVER/REPLAYS/REPLAY.BLK` | 15501 | 1,123,748 | Recorded control streams |

The other level files include `CREDITS.LEV`, `FLAT.LEV`, `IVIEW.LEV` and `TRAIN.LEV`. Menu resources live in `FRNT`, graphics in `GFX`, films in `NFMV/RENDER*.STR`, and interleaved audio in `XA`. An ISO with 2,048-byte sectors preserves ordinary files, including the garage level, scripts and flybys. Preserving the original story films and phone calls requires the raw Mode 2 media sectors. [Disc reader](../src_rebuild/disc) · [Media playback](../src_rebuild/enhancements/presentation/disc_movie.cpp)

### US pressings

Two US pressings exist. The June 1999 volume is dated 14 June and its single-track BIN is 747,002,256 bytes (CRC32 `cd910672`). The July 1999 volume is dated 23 July, its BIN is 747,030,480 bytes (CRC32 `6208af86`) and its files sit 12 sectors later. The table above lists the June pressing. Of the 105 files outside `NFMV` and `XA`, 8 differ:

| File | July 1999 change |
| --- | --- |
| `SLUS_008.42` | Relinked. The chassis banks and event descriptors are unchanged but start `0x340` bytes later. Credits `GameLaunch` is at `0x24754` instead of `0x246d8`, and the game state, tick, car and traffic tables in RAM are `0x340` higher. |
| `MISSION.BLK` | 70,736 bytes. Script 23 gains the message "The trolley's on its way." Script 35 gains opcode 10. The driving-game scripts 56–113 are unchanged. |
| `MIAMI.LEV`, `NEWYORK.LEV` | Edited. Miami is 5,060,608 bytes. |
| `CRED.BIN`, `IVIEW.BIN`, `FRONTEND.BIN` | Relinked. The credit lines, garage values and answerphone table keep their offsets and content. |
| `MCARD.BIN` | Not imported. |

Imports from the two pressings produce identical chassis, events, driving games and credits drive. Films and phone recordings differ only in the sector addresses of their raw headers. [Pressing table](../src_rebuild/driver1/import.cpp)

## Level container and world units

The Miami header begins with the little-endian 32-bit words 37 and 2040, followed by four byte offset/length pairs. Section boundaries are aligned to 2,048 bytes.

| Section | Offset | Length | Contents |
| --- | ---: | ---: | --- |
| Initial load | 2,048 | 108,544 | Names, texture descriptors, palettes, map header, animations, cars |
| Texture pages | 110,592 | 401,408 | Permanent and special pages |
| Resident city | 512,000 | 176,128 | Models, roads, junctions, surfaces, minimap, region directory |
| Streamed regions | 688,128 | 4,347,904 | Cell objects, road data and area assets |

Sections 1 and 3 have type/length headers with types 35 and 36. In Miami each contains 11 nested blocks. Each block is a `u32` type, a `u32` size and that many payload bytes, padded to four bytes. Driver 2 expects the first nested type immediately after its section header. The PC Driver reader recognises many of these types, although its city files have names such as `MIAMI_01.LEV`. [Converter and provenance](../src_rebuild/driver1/converter) · [Upstream PS1 reader](https://github.com/E75/Redriver_ReExtended/blob/bae98313c5b98004220ac4c9d2847c136754c999/src_rebuild/d1dlc/lev_file.cpp)

* **Models and map.** Block 2 at offset 22,584 starts with five signed words describing 300 × 420 cells, 3,000 units per cell, 140 regions and 30 cells per region side. The directory has 61 occupied regions. Block 1 describes 653 model slots. Block 26 identifies streamable assets. Region offsets into the streamed section count sectors.
* **Roads.** Block 8 contains 365 records of 16 bytes. Block 9 contains 234 records of 44 bytes. Blocks 16 and 17 describe road and junction bounds, block 10 the surfaces. The converted Miami network has 418 straights and 234 junctions.
* **Materials and minimap.** Blocks 5, 34 and 25 carry names, page rectangles and palette variations respectively. Miami's minimap in block 24 is 10,480 bytes. Its axes require a quarter turn in Driver 2's display. Newcastle has no block 24, so the importer derives its map from roads and surfaces. [Record definitions](https://github.com/E75/Redriver_ReExtended/blob/bae98313c5b98004220ac4c9d2847c136754c999/src_rebuild/d1dlc/lev_format.h)

The importer groups scenery into the 2,048-unit map cells used by the Driver 2 engine. It keeps object positions in Driver 1 world units, so the distance between objects stays the same. Wheel contacts use a separate 1,500-unit ground grid. The factor 375/256 converts borrowed pedestrian, wheel and camera dimensions to Driver 1 units. Miami's 200-unit crates retain their mesh size and horizontal stacking offsets. The original city scenery supplies their support. [City units](../src_rebuild/Game/city.h) · [Scenery fixtures](../src_rebuild/driver1/runtime/fixtures.cpp)

## Cars, collision and damage

The vehicle physics notes explain how the runtime turns chassis records into wheel forces and collision responses. [Vehicle physics in Driver 1 and Driver 2](vehicle-physics.md)

Block 28 supplies offsets to normal, damaged and distant car meshes. Miami's two civilian near bodies have 134 and 124 faces. The first two detailed player bodies have 233 and 237. The port uses detailed bodies and their matching texture pages for Tanner and traffic. Police use a police body with a light bar. Newcastle has one detailed 233-face body. Older packs missing its car textures can be updated by reimporting the disc. San Francisco at night uses the same `FRISCO.LEV` as daytime. Resolving names must account for page residency. For example, two entries named `TILES1` are 128 × 64, but only page 55 is supplied in the areas, while page 15 occurs in the catalogue.

The US executable holds six banks of eight chassis records at file offset `0x75898`. Each record starts with eight effect/lamp points and four wheel contacts, eight bytes per point, followed by four bytes of power and flags. Twelve shared body contacts start at `0x76B58`. The importer writes `D1PACK1/CARS.BIN`. Chassis selection follows the actual vehicle, including a mission target. For Miami's first car the front and rear axle Z values are 310 and −290. [Chassis](../src_rebuild/driver1/runtime/chassis.cpp) · [Vehicle physics](../src_rebuild/driver1/runtime/vehicle_physics.cpp)

The 6,484-byte files `DTM.BIN`, `DTF.BIN`, `DTL.BIN`, `DTN.BIN`, `DTC.BIN` and `DTI.BIN` provide denting zones for the four main cities, Newcastle and the garage. After the four-byte header come 9 × 6 × 50 vertex indices and 9 × 6 × 70 face indices. A byte of 255 terminates a list. The first five records are player bodies, the seventh is police, the last two are civilian. Block 28 supplies the deformed vertices. Panel materials include `DM0`–`DM3` and pairs such as `COP3`/`COP3DAM`. [Denting](../src_rebuild/driver1/runtime/denting.cpp)

The imported `ROADSURF` section stores the 1,500-unit grid, cell rotations, triangle and quad planes and grass flags. Wheels and body contacts sample this grid. Version `DSG2` appends the original road ID and longitudinal origin for each converted straight. The chase spawner uses these to select the side of the road and a driving lane. The runtime also reads older `DSG1` levels. `ROADBOUNDS` (`DXB1`) preserves the original 20-byte collision primitives by model ID. The runtime caches scenery collision through region eviction. [Road surfaces](../src_rebuild/driver1/runtime/surface.cpp) · [Scenery collision](../src_rebuild/driver1/runtime/scenery_collision.cpp)

## Scripts and Undercover

The first word of `MISSION.BLK` is 496. Its first 496 bytes contain 124 increasing `u32` offsets, starting at 496, 2020 and 2496 and ending at the file size, 70,692 bytes in the June pressing. Adjacent offsets delimit 123 scripts across story and driving-game modes. Every command starts with a 32-bit opcode and has an opcode-dependent payload. In the first script, 22 includes the parameter 60 and a 16-byte field for `THE BANK JOB`. Opcode 19 sets X/Z to (293839, −59343), 52 sets heading 1027, 34 selects city 0, and two instances of 54 place cars. [How the runtime executes the scripts](mission-scripting.md#driver-1) · [Runtime script reader](../src_rebuild/driver1/runtime/story.cpp) · [Upstream PS1 opcode parser](https://github.com/E75/Redriver_ReExtended/blob/bae98313c5b98004220ac4c9d2847c136754c999/src_rebuild/tools/d1conv/spike/d1mission.py)

* The garage interview uses `IVIEW.LEV`, `IVIEW.BIN` and `VOICES.BLK` for its enclosure, six parked cars, slalom, manoeuvre checks and instructor. Scenario 117 uses daylight. The second parked group uses a detailed LA body with the garage `PLAYER1LA` mapping on pages 78–79. **Skip garage** advances to the first answerphone job. [Garage](../src_rebuild/driver1/runtime/garage.cpp)
* `MLADDER.PSX` begins with 182 four-word records containing a command, parameter and two outgoing links. Its tail holds 28 answerphone tables, four offers per room. An eight-byte offer carries a type, message and job link. Disc jobs 1–44 map to scripts 0–43, jobs 53–64 to 44–55. After **The Bank Job**, **Hide the Evidence** leads towards **Case for a Key**, while **Ticco's Ride** leads towards **The Clean Up**. The ladder also selects films, branches and endings.
* Opcode 108 selects a camera flyby. The disc has 43 files in `DRIVER/FB` and 42 story jobs invoke the command. A flyby starts with a point count, followed by equal position and angle arrays. Each entry is four signed little-endian 32-bit words, the fourth padding. Integer Catmull–Rom interpolation uses 20 ticks per segment at 30 Hz. `FB13.FB` skips its last two segments. The title, fade, flyby and handover precede player control and mission timing. [Flyby player](../src_rebuild/driver1/runtime/flyby.cpp)
* Timers use 1/16,384-second units and advance by 546 per game tick. A destination can require low speed, loss of police or a particular arrival time. Ordinary destination radii use world units. The six story chases and eight Pursuit courses use squared horizontal distances. Opcode 92 sets the maximum gap during a chase. Opcode 69 requires a strictly smaller finishing gap. In **Ram the Armored Car** those values are 800,000,000 and 104,857,600 respectively. One San Francisco Pursuit has a finish value of 100,000,000. [Mission rules](../src_rebuild/driver1/runtime/mission_rules.cpp)
* Field 31 is the target damage limit, 10 the player durability and 12 the player damage multiplier in units of 1/4096. **Ram the Armored Car** uses a police target with a threshold of 15,000 and half damage for Tanner. The US executable's collision and chase checks start at loaded addresses `0x3f998` and `0x69e38`. [Damage](../src_rebuild/driver1/runtime/damage.cpp)
* Opcodes 88/89 carry Tanner's vehicle model and position, six panel damage values, total damage, felony and timer. Opcodes 113/114 carry the designated target and its damage. The separate `driver1-story.dat` version 4 persists these fields. Versions 1–3 remain readable. Both campaigns ask before replacing an existing save. The first answer keeps the checkpoint.

## Rail traffic

The US executable's descriptor at file offset `0x79D64` supplies the story route. Descriptors at `0x79FBC` and `0x79FF8` supply two ambient routes with six and four points. Under `D1PACK1/EVENTS/`, the importer writes the story route to `MONORAIL1.BIN` and the ambient routes to `METRO1.BIN` and `METRO2.BIN`. Two 16-bit values give speed and height, followed by 32-bit X/Z pairs. Each ambient train reverses its route at a terminus. The `MONORAIL1` mesh is 1,584 units along local X and 360 along Z. Both ambient routes and the mission train apply a quarter turn from the route heading when drawing this mesh. [Event vehicles](../src_rebuild/driver1/runtime/events.cpp)

The San Francisco event list at US executable offset `0x7A304` references six streetcar descriptors. Each pair serves opposite tracks on the same street. The importer writes the routes in list order as `EVENTS/TRAM1.BIN` through `TRAM6.BIN` using the same format as the monorail. The first two use the longer `TRAM2` mesh and the other four use `TRAM1`. Hyde Street Pickup controls the second car. Its descriptor sets flag `0x10000`, and for that job the US executable starts the car at X −200,000 instead of the route's first point. The car waits 100 ticks, then gains one unit of speed per tick up to 110, and reaches the stop after about 106 seconds. The job's time limit is 105 seconds. The runtime samples the road under both wheel trucks for elevation and pitch, and registers the vehicle's model collision packets with the simulation.

The Miami and Los Angeles event lists also reference ambient objects. The importer writes them to `EVENTS/MIAMI.BIN` and `EVENTS/LA.BIN`. Each file starts with a record count. Each 32-byte record holds the model name, the descriptor flags, speed, height, X/Y/Z angles, the delay at the end of the path and the point count, followed by the X/Z points. Miami has eight `EVENTCAR` cars in opposing pairs 1,850 units above the ground, the `BLIMP` and one `BOEING`. Los Angeles has two `BOEING` airliners. Each object waits 100 ticks before it changes height or steers, and the drawn heading is a quarter turn from the stored angle. The cars follow their two-point paths and start again from the first point. The blimp turns towards each point with a banked hull, sways with its position and reverses at either end of its seven-point path. The airliners keep their descriptor attitude. Flag `0x2000` descends 10 units per tick from 10,000 above the ground, or 20 outside the day variant. Flag `0x4000` climbs 40 units per tick from the runway to 40,000. [Event vehicles](../src_rebuild/driver1/runtime/events.cpp)

The importer also writes the speedboat of **Case for a Key** (descriptor `0x7A034`, flags `0x248`) and the helicopter of **Cosy to the Chopper** (`0x7A070`, flags `0x40548`) to `EVENTS/SPEEDBOAT.BIN` and `EVENTS/HELICOPTER.BIN`. Both wait until the mission starts them, and both are drawn a quarter turn from the stored heading. The San Francisco `HELICOPTER` mesh points along +X. Flag `0x100` marks the helicopter. It climbs 10 units per tick to 1,000 units, 40 to 2,000, 30 to 4,000 and 20 after that. Its speed is a 32nd of its height above 1,000 units. It rolls through the whole turn, and its nose dips 8 units per tick towards twice its speed. The square `ROTOR` disc, 2,644 units across, turns 850 units above the hull. Flag `0x40000` completes the mission at 6,000 units. Opcode 111 chooses what the scene camera follows: 0 is the mission's object and 1–3 are the scene's actors. The PS1 aims 300 units above that object. The mission's last scene uses opcode 111 to watch the helicopter take off.

## Import and city resources

```sh
cmake --build build --target driver1-import
python3 tools/import-driver1.py "$HOME/Downloads/Driver - You Are the Wheelman (USA).zip" \
    --data data --donor /path/to/Driver2CD1.bin
```

The wrapper accepts BIN, ISO or a ZIP containing one data track. The native reader borrows a seekable descriptor and recognises 2,048-byte sectors and the supported 2,352-byte layouts. Without an explicit donor it looks for daytime Chicago in `DRIVER2/LEVELS/CHICAGO.LEV` and then `install/Driver2CD1.bin`. The donor supplies pedestrians, wheels and effects. The 10,915,840-byte `CHICAGO.LEV` must match one of the following SHA-256 hashes.

* `6e45900ed6d89f1cad0783fa38c419810ae4056a9805ceaac5a0a989fdf963cc`
* `7bda219b6d4f2b0f347227bd4e7764755d7c64c23e1502e5776d6a33cd4137c0`

The importer serialises writes to the installation, checks inputs and converted levels, stages the whole pack and publishes it at `DRIVER2/D1PACK1`. Existing standalone Miami installations can still be read. [CLI wrapper](../tools/import-driver1.py) · [Native importer](../src_rebuild/driver1/import.cpp)

The Quest disc library calls `Driver1Import.fromUri(context, uri)` on a worker thread. The adapter opens a descriptor with `ContentResolver` and copies a non-seekable provider stream to temporary cache storage. Errors surface as `IOException`. For Driver 2, call `Driver2Import.fromUri(context, uri)` once per disc. It returns the disc number, so either disc can be imported first. The game discovers installed resources the next time it builds the menu. [Driver 1 adapter](../quest/app/src/main/java/io/github/opendriver2/quest/Driver1Import.java) · [Driver 2 adapter](../quest/app/src/main/java/io/github/opendriver2/quest/Driver2Import.java)

| City | Source LEV | Free-ride start X, Z | Sky day / night / rain | XM day / night |
| --- | --- | --- | --- | --- |
| Miami | MIAMI | 64500, −22500 | 4 / 5 / 6 | 3 / 4 |
| San Francisco | FRISCO | −255000, 203250 | 10 / 11 / 12 | 5 / 6 |
| Los Angeles | LA | −159000, −169500 | 2 / 2 / 3 | 7 / 7 |
| New York | NEWYORK | −87000, 56250 | 7 / 8 / 9 | 0 / 1 |
| Newcastle | CREDITS | −8250, 48750 | 1 / 1 / 1 | 2 / 2 |

`SKY.BIN` has 157 offsets and 13 groups of twelve 64 × 42 BMPs. The importer packs each city's day, night and rain panoramas into three RAW pages. `MUSIC.BIN` starts with 17 offsets to eight XM/PS1 ADPCM bank pairs and the file end. The free-ride scenarios 120–127 use records 88–95 in `MISSION.BLK` and the module index `(scenario + 3) & 7`. Los Angeles and Newcastle each use one scenario. Pursuit music changes position within the selected module.

Los Angeles uses night lighting in story missions, driving games and free rides. Its scripts omit the explicit night command. The city selects the lighting, while the scenario selects the weather. Clear nights use sky group 2 and rainy nights use group 3. [Driver PlayStation manual, Take a Ride](https://www.videogamemanual.com/ps1/Driver%20-%20You%20Are%20the%20Wheelman%20%28USA%29.pdf#page=15)

## Driving games and reference replays

The Newcastle credits run for 3,327 ticks at 30 Hz. The disc's `CREDITS.R` contains controller inputs and director cameras. Replaying those inputs requires the original physics and the civilians involved in the drive. During import, PCSX-ReARMed runs the verified US disc at the addresses of its pressing with its built-in BIOS implementation and writes `CREDITS.DRV` to the user's pack. Each tick stores Tanner and 22 civilian slots, including orientation, model, paint and presence. During the credits the game draws the captured traffic and interpolates its motion between ticks. Interactive chases continue to spawn physical traffic from their own event streams. [Credits importer](../src_rebuild/driver1/credits_import.cpp) · [Credits playback](../src_rebuild/driver1/runtime/credits.cpp)

The six Undercover car chases use the first six groups in `REPLAY.BLK`. The lead car is present before the flyby and its recorded controls advance with gameplay. Opcode 97 links a mission marker to an existing car. In **The Chase** the script releases Tanner and waits two seconds before linking car 23. The target is already driving during those two seconds. Treating opcode 97 as a spawn instruction would give Tanner a two-second head start.

Disc records 56–87 define 32 urban Pursuit, Getaway, Cross Town Checkpoint, Trail Blazer and Survival variants. Records 106–113 define four Dirt Track races and four training runs on `TRAIN.LEV`. The desert uses its original panorama, a Las Vegas-derived colour profile and the shared draw range. Newcastle is available under **Take a Ride**.

Each of the eight Pursuit routes has 15 recordings in `REPLAY.BLK`. Each is 5,220 bytes. The first 3,000 bytes nominally contain run-length encoded controls. Five US recordings extend past this boundary. The sum of run durations determines the actual end. Bytes 3000–4599 nominally hold 400 four-byte traffic spawn/removal events. A spawn selects a candidate cell on a ring 19 cells around the target. At offset 4600 is the duration in ticks, at 4604 the start position and at 4616 the heading. Starting at 4620, signed 16-bit X/Z pairs record checkpoints in units of 1024. The first is about five seconds into the chase, the rest 101 ticks apart. [Chase replay](../src_rebuild/driver1/runtime/chase_replay.cpp)

Opcodes 67 and 68 choose target slot and colour. PS1 slots 1–3 select LEV bodies 0–2 and chassis rows 5–7. All eight Pursuit courses use slot 2, the first civilian body, with colour 3. Undercover's parked cars use the same slot numbering in opcode 54. Slot 0 refers to the player car selected by opcode 64. The replay stores Y at offset 4608. On PS1 the initial body centre is 163 units above ground at the starting X/Z. Initial pitch, wheel forces and torque rounding matter from the first turn. During a ram the target registers damage and the other car receives the impact impulse. Player Pursuit thrust uses the sum of squared X/Z deltas after shifting each by 10. Values up to 9 select 6700, 10–30 select 7400 and larger values select 8000. The target uses its recorded controls. [Controls](../src_rebuild/driver1/runtime/controls.cpp) · [Chase AI](../src_rebuild/driver1/runtime/chase_ai.cpp)

The reference tool reads a US disc and an uncompressed Beetle PSX save state created with the same core. Use a state with Miami 1 selected. `--select` presses Cross. `--follow` moves the observer to keep the target streamed. Without either flag the tool samples a running chase. It writes one CSV row per simulation tick and sends the control-stream identifier to stderr. [Reference tool](../tools/driver1-chase-reference.cpp)

```sh
c++ -O2 -std=c++17 tools/driver1-chase-reference.cpp "$BEETLE_PSX_CORE" -o /tmp/d1-chase-reference
/tmp/d1-chase-reference "$DRIVER_CUE" "$BIOS_DIR" "$PURSUIT_STATE" 300 --select --follow > miami1.csv
```

The recorded porting comparison covered all eight routes plus two additional Miami takes. Across 30,265 ticks it matched position, heading, speed, steering, controls, thrust and gear. Los Angeles 2 tick 1746 required sampling speed within the physics step to compare the same instant. In a separate run of all 120 takes, checkpoint recovery activated in 13. The remaining 107 followed the control stream throughout. Recovery handles persistent divergence, including player interference.

## Recorded geometry checks

The table records the Miami import used for the original geometry checks. A later installed `MIAMI.LEV` is 7,938,048 bytes. Its map header still reports 448 × 640 cells, 2,048 units per cell and 280 regions.

| Miami check | Result from the original geometry checks |
| --- | --- |
| Source LEV SHA-256 | `563815953ce764f8794529cb94e425238d67fba925c2dc51c6e5a9e3384c172d` |
| Converted LEV | 7,655,424 bytes, 448 × 640 cells of 2,048 units, 152 occupied regions out of 280 |
| Start road | Surface 207 in both maps, height −1 on the source and 0 in the port |
| Heights | 494,100 samples including 37,743 on roads. Surface types matched. Two samples differed by 33 against a tolerance of 32. Boundary tests permit neighbouring samples within 24 units. |
| Streaming | Of 106 inspected regions, two had 12 missing model bindings and four had seven missing texture-page bindings. Those locations can lose detail during streaming. |

San Francisco's 53,188 road samples differed by at most 16 units. Four of New York's 56,406 exceeded 32, with a maximum of 39. Both retain local off-road differences. The earlier desktop checks covered day and night starts in all five cities. A previous Quest 3 smoke test imported all five via the URI adapter and measured 71–72 fps on short day drives at 1680 × 1760 per eye. These figures apply to the routes and build used in that test.

![Miami daytime drive in the desktop build](images/driver1-miami.jpg)

![Day and night starts in Miami, San Francisco, Los Angeles, New York and Newcastle](images/driver1-cities.jpg)
