# Mission and cutscene scripting in Driver and Driver 2

Both games run their missions in the Driver 2 mission engine. Driver 2 missions are bytecode programs that the original stack machine runs. A Driver 1 mission is a list of records read from the disc's `MISSION.BLK`, and a separate runtime interprets it. The Driver 2 engine starts that runtime from a five-word script, and the runtime borrows the engine's timer, messages, target markers and end-of-mission handling. In-game cutscenes and recorded chases are replays: controller streams, director cameras and traffic spawn records. Driver 1 has no replay cutscenes. Its scripts stage short scenes with pedestrians and a moving camera, and they open with spline camera flybys. [Driver 2 engine](../src_rebuild/Game/C/mission.c) · [Driver 2 cutscenes](../src_rebuild/Game/C/cutscene.c) · [Driver 1 story](../src_rebuild/driver1/runtime/story.cpp) · [Driver 1 scripts](../src_rebuild/driver1/runtime/objectives.cpp)

## Simulation tick

`StepGame` calls the scripting systems in this order on every 30 Hz tick: `StepEvents`, `HandleMission`, `HandleInGameCutscene` and `HandleDrivingGames`. The camera is selected later in the same tick. While an in-game cutscene runs, `CutsceneCameraChange` supplies the shots. During a replay, `CheckCameraChange` follows the director's cameras. [Game loop](../src_rebuild/Game/C/main.c)

`HandleMission` returns without running any threads while the mission title fades, during an in-game cutscene and during the letterbox that precedes one. It then runs the 3-2-1-go countdown and the game-over sequence. Next it decrements the message timers and the delay between chase hits, steps both player timers and thrown bombs, and finally runs the threads. On the first frame of a mission with a countdown (header type bit 4), the engine runs every thread once to set up the mission, clears the messages, stops all threads and restarts thread 0 at the beginning of the script.

## Driver 2

### Mission files

`LoadMission` first looks for `MISSIONS\M<n>.D2MS`, a standalone file a developer can use to replace one mission. If that file is absent, it reads entry `n` from the table of 32-bit words at the start of `MISSIONS\MISSIONS.BLK`. The low 19 bits of the entry give the offset and the high 13 bits the length passed to the file loader. A zero entry is not a valid mission. The loaded image has five parts:

| Part | Location | Contents |
| --- | --- | --- |
| Header | `MS_MISSION` at the start | Identifier `D2MS`, city, time, weather, start position, timer, police, messages, models, cutscene count |
| Targets | `header + header.size` | `MAX_MISSION_TARGETS` (16) `MS_TARGET` records of 64 bytes |
| Script | After the targets | 32-bit words |
| Strings | `script + header.strings` words | Zero-terminated messages. All message fields and script string operands are byte offsets into this area. |
| Route | `strings + header.route`, if non-zero | `ROUTE_INFO`: up to 1,000 temporary junctions and the `LEAD_PARAMETERS` of the lead AI |

The engine clears the identifier after checking it. A non-zero `region` field confines the mission to one region (multiplayer levels) and disables streaming. A mission with a route loads the `LEAD.BIN` overlay and disables police. Any other mission loads `PATH.BIN`. If `MISSIONS\PATH<n>.0` exists, its 640 bytes overwrite targets 4–13 with a helicopter path. [Header and target layouts](../src_rebuild/Game/dr2types.h)

| Header field | Use |
| --- | --- |
| `type` | Bit 2: start on foot. Bit 4: 3-2-1-go countdown of 96 ticks with the controls locked. Bits `0x30`: felony bar. 0 shows it, `0x20` shows it with display flag 2, `0x10` and `0x30` hide it. |
| `timer`, `timerFlags` | Initial seconds. `0x8000` counts up, `0x4000` completes the mission when the clock runs out, `0x2000` starts a bomb countdown, `0x1000` gives a bomb timer. |
| `cops` | Minimum and maximum police, speed and power scales (4096 = 1.0). A maximum of 4 means the police never ping in, except in Survival, where they batter the player. |
| `msgCarWrecked`, `msgOutOfTime`, `msgComplete`, `msgDrowned`, `msgPoliceCar`, `msgDoorsLocked` | String offsets for standard events. An offset of −1 shows nothing. |
| `residentModels[5]`, `playerCarModel`, `playerCarColour`, `maxDamage` | Car models kept in memory, the player car, and the damage at which it is wrecked |
| `nCutscenes` | Number of in-game cutscenes to preload. See [In-game cutscenes and chases](#in-game-cutscenes-and-chases). |

Story missions 1–40 take their titles from `MissionName`. Missions 8, 12 and 37 have no entry of their own and show the title of the mission before them.

### Story ladder

`MissionLadder` in `glaunch.c` orders the story. Each step stores a 3-bit type, a 5-bit recap chapter, 7 bits of data and the disc number. `DML_FMV` adds a film to a queue of up to four. `DML_MISSION` plays the queued films, sets `gCurrentMissionNumber` and launches the mission. `DML_RECAP` steps are skipped. `DML_CREDITS` plays the closing films with the credits and unlocks a cheat. When a saved game resumes on a step that has a recap chapter, the engine first plays the recap film, 97 for chapters 1–11 and 98 for later chapters, up to that chapter's end frame. The US discs use their own table of end frames. [Story ladder](../src_rebuild/Game/C/glaunch.c)

### Script machine

The script is a sequence of 32-bit words. The top byte of each word selects its class:

| Top byte | Class | Action |
| --- | --- | --- |
| `0x00`, `0xFF` | Literal | Pushes the word: values 0 to 2²⁴−1 and −1 to −2²⁴ |
| `0x02` | Variable reference | Pushes the identifier. Only operators resolve it to a value. |
| `0x01` | Command | Pops its operands and acts |
| `0x03` | Operator | Pops two values, resolves variables and pushes the result |
| `0x04` | Function | Pops its operands and pushes a result |

Operands are pushed before the command that uses them, so a command pops its last operand first. The engine has 16 threads, each with a 16-word stack. Each thread records which player it serves. Every tick, `HandleMissionThreads` runs each active thread in turn until the thread yields, while no game over, cutscene or letterbox is pending. A thread yields when it jumps backwards, so the instruction it jumps back to runs on the next tick. A forward jump continues in the same tick. A jump offset of −2, −1 or 0 stops the thread, as do `StopThread` and any unknown operator or function. Unknown commands are ignored. After each thread, the engine creates any car the thread requested.

Jump offsets count words from the word after the command. A new thread started by `StartThread...` begins at the calling thread's current position plus the operand.

| Word | Command | Stack operands (last pushed first) |
| --- | --- | --- |
| `0x1000001` | Branch if zero (`BranchIf` in the source): jumps when the condition is 0, continues otherwise | offset, condition |
| `0x1000010` | `SetVariable` | variable, value |
| `0x1000011` | `Jump` | offset |
| `0x1000021` | `CompleteAllActiveTargets` for the thread's player | — |
| `0x1000022` | `MultiCarEvent`: places up to five parked event cars from a `Target_MultiCar` record | target |
| `0x1000030` | `SetPlayerFelony`, on the car or on Tanner on foot | felony |
| `0x1000040` / `0x1000041` | Switches the player's timer to counting up, or back to counting down from its current value | — |
| `0x1000042` | Gives the mission a bomb timer (`0x1000` in `timerFlags`) | — |
| `0x1000050` | `ShowPlayerMessage`, priority 0 | string, seconds |
| `0x1000051` | `PlayCutscene`: completes the player's active targets, then starts cutscene `n` with its XA dialogue | cutscene |
| `0x1000054` | `SetStealMessage`, shown when a target becomes a car to steal | string |
| `0x1000055` | `ShowOutOfTimeMessage` | — |
| `0x1000070` | `TriggerEvent`: starts a level event, such as a bridge, train or detonator | event |
| `0x1000071` | `AwardPlayerCheat` and saves the profile. Bits 0, 4, 8, 12, 13, 14, 15, 16 and 17 unlock cheats 5, 6, 7, 8, 11, 2, 1, 3 and 4. | bits |
| `0x1000080` | `SetDoorsLocked` | 0 or 1 |
| `0x1000090` | `SetRaining` | — |
| `0x1000100` | `SetCameraEvent`: switches to the event's special camera | — |
| `0x1001000` | `StopThread` | — |
| `0x1001001` | `SetMissionComplete` | — |
| `0x1001002` | `StartThreadForPlayer`: new thread for the same player | offset |
| `0x1001003` | `StartThread2`: new thread for player 2 | offset |

The operators are `0x3000003` AND, `0x3000004` OR, `0x3000005` not equal, `0x3000006` equal, `0x3000007` greater than, `0x3000008` less than and `0x3000009` addition. After `push A, push B`, an operator computes `B op A`. The logical operators push 0 or 1.

| Variable | Read | Write |
| --- | --- | --- |
| `0x2000008` | The player timer in whole seconds | Starts the timer at that many seconds |
| `0x2000100` | `gCopDesiredSpeedScale` | Same |
| `0x2000101` | `gCopMaxPowerScale` | Same |
| `0x2000102` | `gMinimumCops` | Same |
| `0x2000103` | `maxCopCars` | Same, and enables police. A value of 4 applies the same rule as the header. |

Rides with police turned off ignore writes to `0x2000102` and `0x2000103`.

The only Driver 2 function is `0x4000020`, `ProcessTarget`. It pops a target index, evaluates that target for the thread's player and pushes 1 when the target is complete. A completed target returns 1 immediately. Most mission logic consists of loops that poll a target until it completes:

```
loop:  push <target>
       0x4000020          ; ProcessTarget → 0 or 1
       push <loop - next> ; negative offset
       0x1000001          ; zero: jump back and yield until the next tick
       ...                ; target complete: carry on in the same tick
```

The engine clears every target's visibility flags before the threads run. `ProcessTarget` marks a target active and visible again, so the map and overlay show only the targets that a thread polls in the current tick. Debug builds log each command through `MR_DebugWarn`. `LoadMission` contains a disassembler disabled with `#if 0`.

### Targets

| Type | Behaviour |
| --- | --- |
| 1 `Target_Point` | Completes within `radius` of the player in X/Z. See the flags below. |
| 2 `Target_Car` | Creates and supervises a mission car. See the behaviours below. |
| 3 `Target_Event` | Triggers `eventId` once and keeps a pointer to the event's position. If `loseMessage` is set, the mission fails when the player is more than 30,000 units from the event. It never completes by itself. |
| 4 `Target_Player2Start` | Start position of the second player |
| 5 `Target_MultiCar` | Up to five parked event cars for `MultiCarEvent`. An X of `0x80000000` ends the list. |

Flags are `TARGET_FLAG_*` in [dr2types.h](../src_rebuild/Game/dr2types.h). Bits `0x1`/`0x800` mark a target active for player 1 or 2, `0x2`/`0x100` completed, and `0x200`/`0x400` visible.

A point target has the following additional properties:

* `actionFlag` makes Tanner perform an action, such as planting a bomb or opening a garage. The top 16 bits hold the message offset and the low 4 bits the seconds to wait before showing it, and bits 4–15 count the ticks spent in the zone. The target completes only while `TannerActionHappening()`.
* `loseTailMessage` prevents completion while police pursue and shows the message once.
* Flag `0x800000` requires the player to be in a car. Flag `0x400000` reports the zone without latching completion. Flag `0x100000` moves the point with the boat through `OffsetTarget`. Flag `0x200000` sets the stop-cops zone once. A non-zero `height` checks the vertical distance, for the train.
* Secret races use bits `0x3000000` for the lap checkpoints and the start/finish line. Capture the Flag uses `0x30000` for the bases and the flag.

A car target whose `slot` is −1 requests a car. It does so when the player is within 18,000 units, or at any distance for a type 3 lead car that is not a random chase. Only one request is outstanding at a time (`Mission.CarTarget`). If no slot is free, the engine retries on later ticks. `MRCreateCar` places a parked car, or a Rio limousine for type 2, and moves police cars to slots after the replay streams. A type 3 car without `CARTARGET_FLAG_RANDOMCHASE` becomes the second player under `CONTROL_TYPE_LEAD_AI` and receives a damage bar. The new car's `inform` field points at the target's flags. When the car leaves the world, the car system clears `TARGET_FLAG_CAR_PINGED_IN`, and the target fails with `tooFarMessage` unless it is type 1.

The car's behaviour is selected by `car.flags & 0xF0`:

| Value | Behaviour |
| --- | --- |
| `0x00` | Chase or damage. With `maxDamage > 0`, the damage bar is shown. For a random chase, `maxDamage` counts the hits that remain: `RegisterChaseHit` subtracts one with at least 20 ticks between hits. When it reaches 0, the replay ends, the car becomes confused, an optional pedestrian escapes, and the car becomes a car to steal or the target completes. Beyond 15,900 units the mission fails. Beyond 12,900 Tanner speaks the "getting far" line. |
| `0x10` | Tail. The proximity bar shows the distance. Closer than 4,000 or farther than 15,900 fails. Closer than 7,000 or farther than 12,900 gives a warning. Messages and speech are packed into `closeMessages` and `farMessages`. |
| `0x30` | Steal. Completes when the player gets into the car. Except in missions 14, 19 and 28, wrecking it fails the mission. |
| `0x40` | Escape. Completes once the police pursue. |
| `0x50` | Cops and Robbers. Completes when the car reaches `maxDamage`. |

Other car flags set a car that throws bombs (`0x4`), a police car (`0x8`), a car to steal after the chase (`0x10000`), a car on its roof (`0x40000`), a wreck (`0x80000`), an escaping pedestrian (`0x100000`), a detonator car (`0x200000`), and the car Tanner returns to (`0x400000`/`0x800000`). Type 1 cars with a non-zero `maxDistance` start to drive when the player approaches, as the vans at Caine's compound do.

### Timers, messages and the end of a mission

`MR_TIMER` counts 3,000 units a second, 100 per tick. A rising timer stops at 59:59.99. When a falling timer reaches zero, the mission fails, unless `COMPLETE_ON_OUT` completes it instead. With a bomb timer and an armed detonator, the timer gains three seconds and completes the mission when they run out. With `BOMB_COUNTDOWN`, failing the mission blows up the detonator car.

`SetPlayerMessage` replaces the current message only if it has expired or the new one has the same or higher priority. Standard events use priority 2 and the end of a mission priority 3. `SetMissionComplete` chooses the closing message for the game type and records `gFurthestMission`. If a bomb countdown is running, it fires the detonator first. `SetMissionFailed` shows the out-of-time message or the Cops and Robbers result. Both functions end the in-game cutscene, pause the timers and set a 60-tick `gameover_delay`. Once the delay has passed and the messages have expired, `HandleGameOver` saves progress and opens the pause screen. The same function wrecks the player after 180 ticks on its roof or at full damage, and drowns Tanner after 64 ticks in deep water.

### In-game cutscenes and chases

Each mission's cutscene file is `REPLAYS\CUT<n>.R` for missions below 21 and `REPLAYS\A\CUT<n>.R` from 21 upwards. It begins with `CUTSCENE_HEADER`: a maximum size and 15 entries, each with an offset in 4-byte words and a size. An offset of `0xFFFF` marks an unused entry. Entries 0 and 1 are the mission's scenes, and entries 2–14 are the 13 recorded takes of its chase. `GetRandomChase` selects a take other than the previous one.

`PreProcessTargets` preloads the first `nCutscenes` entries and the selected take when a random-chase target is present. The first entry loaded goes directly into the replay buffer, so that `PlayCutscene 0` on the first tick needs no copy. Up to four more entries wait in `CutsceneBuffer` and are copied into the replay buffer when triggered. Each entry is a replay:

| Part | Contents |
| --- | --- |
| `REPLAY_SAVE_HEADER` | Magic `0x14793209`, or `D2CR` for a replacement chase, number of streams, an event to trigger at the start (`CutsceneEvent`) |
| Streams | `REPLAY_STREAM_HEADER` (`STREAM_SOURCE`, size in bytes, length in ticks), then three-byte `PADRECORD`s: buttons, analogue byte and repeat count |
| Cameras | 60 `PLAYBACKCAMERA`s, omitted under `D2CR` |
| Pings | 400 `PING_PACKET`s: the tick, slot and cookie of each traffic car that spawns |

Cutscene streams are appended after the live streams. Their player indices start at `CutsceneStreamIndex`. `Get` expands the run-length controls one tick at a time. `cjpPlay` decodes the steering angle (bits 8–11 through `AnalogueUnpack`) and the buttons (`word & 0xF0FC`). Each recorded car therefore drives through the normal physics, as it did when recorded. During a chase, `GetPingInfo` spawns traffic at the recorded ticks so that the lead car meets the same cars. [Replay streams](../src_rebuild/Game/C/replays.c)

The `flags` field of `STREAM_SOURCE` controls how a stream joins the scene. With bit `0x1` clear the stream drives a car, or with source type 2 a pedestrian. With the bit set it places a parked car. Bit `0x2` leaves the car in the world under `CONTROL_TYPE_CUTSCENE` when the scene ends. Bit `0x4` marks the player's stream. The live player is removed at the start, and when the scene ends this stream's car becomes `MainPlayer` in slot 0, so the player continues from the position where the scene left off.

`TriggerInGameCutscene` starts a scene immediately within the first three ticks of a mission. Later in a mission it first draws a 28-tick letterbox and sets `gCutsceneAtEnd`, which gives the player's stream the player car's model, paint and damage. While the scene runs, the engine removes traffic and pedestrians, locks the controls and stops the mission threads. The scene lasts as long as its longest stream, and the letterbox closes during its last 28 ticks. `ReleaseInGameCutscene` restores the player, the camera and the replay buffer. Skipping from the pause menu sets `gSkipInGameCutscene`. The original then steps the game without drawing. This port steps up to 48 ticks for each frame it presents and fades to black. [Presentation clock](../src_rebuild/enhancements/presentation/drive_clock.cpp)

A shot starts when `CameraCnt` minus the scene's start tick reaches its `FrameCnt`. `cameraview & 7` selects the camera mode, bit `0x8` makes a fixed camera track a car, and `angle.pad` names the car, counted from `CutsceneStreamIndex`. When the next shot's view has bit `0x80` set and the current mode is 1 or 5, `IsMovingCamera` moves the camera between the two shots. Position follows an ease-in/ease-out cosine curve, while angles interpolate linearly along the shorter direction. [Director cameras](../src_rebuild/Game/C/director.c)

A type 3 car target with `CARTARGET_FLAG_RANDOMCHASE` and `cutscene ≠ −1` starts a chase when the player comes within `maxDistance`, unless the mission is still counting down. `TriggerChase` loads take `gRandomChase` with the same loader but sets `gInGameChaseActive` rather than `gInGameCutsceneActive`. The player keeps control and the shots play no part. The target follows the recorded stream, and the mission timer is set to the take's length minus five seconds, or plus five in missions 2, 4, 6, 10 and 18. If the timer runs out, the target has escaped.

`REPLAYS\ReChases\CUT<n>_N.R`, if present, replaces chase entries 2–14. Debug builds define `CUTSCENE_RECORDER`, which can record a new chase over the mission and save it in this format. `-chase <n>` fixes the take. [Cutscene recorder](../src_rebuild/Game/C/cutrecorder.c)

## Driver 1

### Data and numbering

The importer copies `MISSION.BLK`, `MLADDER.PSX`, the flybys `FB*.FB`, `VOICES.BLK` and `REPLAY.BLK` from the disc to `D1PACK1`. The scripts stay in their original format. [Disc formats](driver1-formats.md#scripts-and-undercover)

| Mission number | Content | Disc script |
| --- | --- | --- |
| 1200–1255 | Undercover jobs and later stages | 0–55 (disc jobs 1–44 and 53–64) |
| 1317 | The Interview in the garage | 117 (disc ID 174) |
| 1056–1087, 1106–1113 | Driving games | 56–87, 106–113 |
| 900 + 2 × city + 0/1 | Take a Ride | Free-ride records 88–95 for music and weather |

### Running inside the Driver 2 engine

For a story job or a driving game, `LoadMission` loads Driver 2 mission 50 as a container for the header, targets and strings, and then replaces the header from the Driver 1 data. It also replaces the script with five words:

```
0x4000022    ; function: Driver1Story::step() → 1 when the script finishes (0x4000021 for driving games)
0xFFFFFFFD   ; literal −3
0x1000001    ; branch if zero: back to the function, yield until the next tick
0x1001001    ; SetMissionComplete
0x1001000    ; StopThread
```

The Driver 1 runtime is thus called once per tick from thread 0, and it reports completion through the normal engine. It fails a mission through `SetMissionFailed`. `SetMissionComplete`, `SetMissionFailed` and `ResetPlayerMissionTimer` have Driver 1 branches for the closing text and the clock. `HandleGameOver` calls `Driver1Story::finish` in place of the Driver 2 save. Markers are written into `MissionTargets` as Driver 2 targets, so the map and overlay draw them unchanged.

### Campaign ladder

`MLADDER.PSX` begins with a count of 182 nodes. Each node consists of four 32-bit words: type, data, next and otherwise. A count of 28 answerphone rooms follows, each with four 8-byte offers giving a type, a message and a node. `Driver1Story::dispatch` walks the ladder from the saved node:

| Type | Node | Action |
| --- | --- | --- |
| 0 | `setCity` | Continues. The job's script selects the city. |
| 1 | `room` | Shows the answerphone offers of type 2 and saves |
| 2 | `drive` | Launches the job's script |
| 3 | `movie` | Plays `RENDER<data>.STR`, if the pressing has it |
| 4 / 5 | `trigger` / `ifFlag` | Sets flag 0 or 1, or follows `otherwise` if the flag is clear |
| 6 | `ifOk` | Follows `otherwise` if the last job failed |
| 7 | `jump` | Continues at `next` |
| 8 | `stop` | Saves and starts the Newcastle credits |
| 9 | `quitOnFail` | Returns to the menu if the last job failed |

A failed job normally restarts. A job whose next node is `ifOk` may fail, and the story continues along the other branch. A new game first plays film 0 and the Interview. `driver1-story.dat` stores the node, flags, the result, and the cars carried over with their condition. Replaying a finished job from the menu also plays its later stages and the films between them. `-driver1-stage <script> [x z heading]` starts any story script, including a later stage, from a given car. [Command line](../src_rebuild/Game/C/main.c)

### Records

`Driver1Story::installed` checks the ladder and decodes scripts 0–55 and 117 into `Record` lists. Each record is a 32-bit opcode followed by a fixed number of words, or by a count and that many entries. Opcodes 2, 22 and 70 can carry a zero-terminated string. A script must contain a city and a title and end with opcode 1. Opcode 98 positions the garage door model, and the loader reads it before the script runs.

`runMissionTick` executes records from the current position. A blocking record returns and is tried again on the next tick. When variable 45 is 0, the runtime executes one record per tick. Before the records, every tick updates the markers, checks the cargo and the wreck limit, steps the mission object, and plays any sound cues and ambient lines that are due.

| Op | Words | Action |
| --- | ---: | --- |
| 1 | 1 | End of script: the job is complete |
| 2 | 3 (+text) | Sets variable `a0` to `a1`. For string slots 0, 5, 7, 17, 20, 21, 22, 23, 36, 64 and 65, `a1` is the length of the text that follows. |
| 4 | 7 | Sound cue `a0`. Type `a1 = 4` plays sample `a2` at volume `a3` and pitch `a4` after `a5` ticks. |
| 7 | 1 | **Blocks** until the current objective is met. See [Objectives and failure](#objectives-and-failure). |
| 8 / 9 | 1 / 2 | Starts the clock counting up, or down from `a0` |
| 10 / 11 | 1 | `STOPPLAYER` / `RELEASEPLAYER` |
| 19, 52, 34 | 3, 2, 2 | Start X/Z, heading and city (0 Miami, 1 San Francisco, 2 garage, 3 Los Angeles, 5 New York) |
| 20 | 2 + 3n | Places `n` parked police cars at heading, X, Z |
| 22 | 3 + text | Shows a message for `a0` ticks |
| 24 | 2 | **Waits** `a0` seconds |
| 25, 69 | 4, 5 | Destination 0, or destination `a0`: radius, X, Z |
| 28, 29, 58 | 1 | Pauses, resumes, or stops and hides the clock |
| 30, 31, 39, 40, 66 | 1 | Rain, night, dusk, dawn and snow, applied at load |
| 35, 36, 37 | 2, 1, 1 | Sets the clock limit for arriving too early, then turns the check on or off |
| 38, 49, 50 | 2, 1, 1 | Police count, then police off or on |
| 53 | 2 | Raises felony to at least level `a0` |
| 54 | 7 | Parked car `a0`: body slot, colour, heading, X, Z |
| 63 | 1 | Loads the cargo |
| 64, 67, 68 | 2 | Player body, chase target slot and colour |
| 65 | 2 | Sets every panel's damage |
| 70 | 4 + text | Hint shown near destination `a0` for `a1` ticks |
| 74, 80, 82, 83, 77, 78, 111 | | Scene. See [Scenes](#scenes). Op 78 **blocks** until the scene ends. |
| 87 | 1 | **Waits** for the mission object to finish its route |
| 88, 89 | 1 | Saves the player car, or restores it into the next stage |
| 92 | 3 | Outer radius of destination `a0` |
| 96 | 3 | Clears destination `a0` unless bit 0 of `a1` is set |
| 97 | 3 | Links destination `a0` to a car: 0–11 parked, 23 chase lead, −1 mission object, −2 gang car. **Retries** until the car exists. |
| 102 | 1 | **Waits** for an oncoming traffic car and makes it the gang car |
| 103 | 4 | Speech cue `a0`: line `a2` after `a1` ticks |
| 104 | 2 + n | Ambient lines spoken at random |
| 108 | 2 | **Plays** flyby `a0` |
| 113, 114 | 3, 2 | Saves the target car, or restores it in the next stage |

The decoder accepts other opcodes with their sizes, and the runtime ignores them. The opcode list in the [decoder](../src_rebuild/driver1/runtime/story.cpp) is the full list of known sizes.

| Variable | Use |
| --- | --- |
| 1 | Player felony |
| 3 | Objective: 0 destinations, 4 scare the passenger, 5 chase, 6 damage a car |
| 8, 9 | Pursuer body: police (slot 3), unmarked (slot 2), or a random mix of the two |
| 10, 12 | Player durability, and damage taken in units of 1/4096 |
| 13 | A destination counts only after losing the police |
| 15, 42, 43, 47–49, 51, 53, 57 | Police rules: respawn, speed, power, increases with felony, battering, immortality, roadblocks. See [mission_rules.h](../src_rebuild/driver1/mission_rules.h). |
| 16 | Scare target, default 1,650 |
| 31, 56 | Target damage limit, default 100, and whether the damage bar is shown |
| 32, 33 | A destination requires a speed below the limit |
| 37 | Starts the mission object |
| 45 | 1 (default): runs records until one blocks. 0: one record per tick. |
| 46 | Minimum police |
| 59–61 | Ambient lines: enable, or only during a pursuit, minimum delay and random range |
| 62 | Laps (driving games) |
| 71 | **Bait for a Trap**: keeps watching the pursuer in slot 0 after its marker is cleared |
| Strings 5, 7, 20, 21, 23 | Out of time, too early, lose the police, wrecked or cargo lost, lost him |

### Objectives and failure

Op 7 checks the objective selected by variable 3:

* **Destinations.** The first active destination within `radius` completes and is cleared. A destination is considered only within its outer radius, at least 24,000 units. Variables 13, 32/33 and the early-arrival check can each prevent completion. Arriving too early also raises felony. The nearest destination with a hint shows its text.
* **Scare the passenger.** `TaxiScare` scores the driving until it reaches variable 16.
* **Damage a car.** The linked car must reach variable 31. The mission fails if the gang car leaves the world.
* **Chase.** The lead follows its recorded controls from `REPLAY.BLK`. `ChaseRange` compares squared distances. The lead escapes beyond `outer` (op 92) at any time, or at the end of the recording if it is not within `radius` (op 69). Damage at the limit or the end of the recording within range catches it. [Chase replay](../src_rebuild/driver1/runtime/chase_replay.cpp)

When the last op 7 of a script is met, the runtime locks the controls, because some endings wait for dialogue or an event before `STOPPLAYER`, or omit it. A mission also fails if the car is wrecked, the cargo is lost or the clock runs out.

The clock counts 16,384 units a second, 546 per tick, and the Driver 2 timer displays it. During a chase the clock shows the time left in the recording.

### Scenes

Driver 1 stages its cutscenes with the live game. Ops 82 store four route points of four words each (X, Y, Z, flags), and op 83 selects one pair of points for the actors and one for the camera. Op 74 sets the number of actors, and op 80 describes each: an X/Z offset, a stride (walk, or run above 20) and an appearance. Op 77 starts the scene, and op 78 waits for it to end.

`flags & 7` of a route point selects its frame of reference: 0 world, 1 the player car, 2 the camera, 3 the chase lead, 4 the player car rotated with the car, and 6 the lead rotated. With bits 8 or 16, an actor walks to or from the car door that faces the other point, or the door on the far side. Actors start 22 ticks apart when running and 40 when walking. The camera eye moves in a straight line between its two points for the length of the scene and looks at the first actor. After op 111 0 it looks 300 units above the mission object, which **Cosy to the Chopper** uses to watch the helicopter take off. The controls stay locked until the scene ends.

### Flybys

Op 108 loads `FLYBY\FB<id>.FB`: a point count from 4 to 32, then equal arrays of positions and Euler angles, each entry four 32-bit words. The title card is shown for as long as the pending message, and then the camera fades in from black at 4 levels a tick. The camera follows an integer Catmull–Rom spline at 20 ticks a segment and stays on the driving camera for 10 ticks before releasing the script. `FB13.FB` skips its last two segments. Skipping a flyby ends it at once. [Flyby player](../src_rebuild/driver1/runtime/flyby.cpp)

### Stages that continue a job

Scripts 44–55 have no title. They are later stages of a job, and the ladder runs them without a phone room in between. Op 88 saves the player car and its condition: panels, damage, felony and clock. In the next stage, op 89 restores it, and if the script has no start command the stage begins where the car stopped. Ops 113 and 114 do the same for one target car.

### Driving games

Driving-game scripts use the same records, but the runtime does not execute them. `readDrivingGame` reads the start position, time limit, police, checkpoints (op 25, or op 86 for the cones of Trail Blazer), laps, target car and messages into `DrivingGame`, and `Driver1StepGame` applies the rules of the game type each tick. Getaway completes when the player has been seen and has lost the police. Trail Blazer completes after the last cone. Survival has no completion. Pursuit asks `ProcessTarget` to create the recorded car and uses `ChaseRange`. Checkpoint races and the desert circuit poll the checkpoints with `ProcessTarget`, and the desert counts laps. [Driving games](../src_rebuild/driver1/runtime/driving_games.cpp) · [Parameter reader](../src_rebuild/driver1/game_import.cpp)

### Credits drive

The Newcastle credits are Driver 1's only replay cutscene. `CREDITS.R` holds Tanner's run-length controls followed by 60 `PLAYBACKCAMERA`s, the same structure Driver 2 uses. The cameras form a list linked by `next`, ending at 127. `CREDITS.DRV`, captured during import, supplies the traffic for each tick. [Credits playback](../src_rebuild/driver1/runtime/credits.cpp) · [Disc formats](driver1-formats.md#driving-games-and-reference-replays)

## Comparison

| | Driver 2 | Driver 1 |
| --- | --- | --- |
| Program | Stack bytecode, 16 threads | Linear records, one position per script |
| Waiting | Backward jump to a target poll | Blocking records: op 7, 24, 78, 87, 97, 102, 108 |
| State | Five engine variables, target flags | 80 integer and 80 string slots, 10 destinations, 12 parked cars |
| Story | Fixed `MissionLadder` in the executable | Branching `MLADDER.PSX` with phone rooms and flags |
| Cutscenes | Replays with streams, cameras and traffic pings | Scripted pedestrian scenes and camera flybys |
| Chases | 13 takes per mission in `CUT<n>.R` | 15 takes per chase in `REPLAY.BLK` |
| Timer | 3,000 units a second | 16,384 units a second, displayed by the Driver 2 timer |
