# Patrol mode (design)

Status: design draft, not implemented.

**Patrol** is a separate main-menu mode for Driver 2 cities. The player drives a police car through the city during a shift. They respond to calls from dispatch and to offences they see themselves. At the end of the shift they get a rating. Driver 1 cities are out of scope for now: their chassis, mission rules and recorded chases would double the testing.

## Decisions

| Question | Decision |
| --- | --- |
| Entry point | A separate main-menu item, **Patrol**. It is not a variant of **Take a Ride** or an option. |
| Structure | A shift with a rating. A failed call lowers the score and does not end the shift. |
| Cities | Driver 2 only. |

## Building blocks already in the port

| Need | Existing code |
| --- | --- |
| Fleeing target car and wreck-to-stop | Pursuit game type `GAME_PURSUIT` and `Target_Car` targets with `CARTARGET_FLAG_ESCAPE_TARGET`. [Mission targets](../src_rebuild/Game/dr2types.h) |
| Tailing without being seen | Proximity car targets (`CATTARGET_FLAG_PROXIMITY_TARGET`). |
| Player as the police side | `GAME_COPSANDROBBERS` and `CARTARGET_FLAG_ISCOP`. Check how much of the "player is a cop" logic these already provide. [Mission logic](../src_rebuild/Game/C/mission.c) · [Targets](../src_rebuild/Game/C/targets.c) |
| Dispatcher voice | `CopSay(phrase, direction)` plays the original police radio lines with a heading. [Game sounds](../src_rebuild/Game/C/gamesnd.h) |
| Offences and scenes | Street events: reckless drivers (`weaving`, `crossing`), accidents, spills, breakdowns, roadworks, the alley shootout and NPC chases. [Event kinds](../src_rebuild/enhancements/city/street_event_site.h) |
| Pulling a car over | `beginTrafficStop` stops a suspect and a patrol car. An officer walks to the driver's window and back. [Incidents](../src_rebuild/enhancements/city/street_incidents.cpp) |
| Placing parked cars | `parkCar`. |
| Yielding traffic | Smart traffic already keeps lanes and moves right. [Player settings](enhancements.md#player-settings) |
| Replay determinism | Street events are seeded and stored in the replay header (`QuestSaveStreetEvents`). |

## Shift structure

- **A shift** lasts a fixed number of minutes or calls. The city, time of day and weather are chosen as in **Take a Ride**.
- **Between calls**, existing street events become opportunities. A reckless driver can be pulled over, and an accident or a spill can be secured. Dispatch calls arrive on top of this. This keeps the time between calls from turning into empty driving.
- **The rating** adds points for completed calls and response time. It subtracts points for:
  - injured pedestrians;
  - damaged civilian cars;
  - damage to the patrol car;
  - failed calls.

  Without these penalties the best tactic is to ram everything.
- **The summary screen** at the end of the shift lists the calls, their outcomes and the score.

## The player as police

This comes before any call:

- **No felony against the player.** Disable the felony bar so NPC police do not chase the player.
- **A siren** on a button, with lights on the patrol car.
- **Traffic yields to the siren.** Civilian drivers move right and slow down. Patrol forces smart traffic on, whatever the menu option says, because the mode owns its own rules.
- **NPC patrols** work with the player during pursuits, for example by setting up roadblocks.

## Damage and repair

Pursuits wreck the patrol car. Repair is part of the shift economy: damage must cost something, or ramming everything becomes the best tactic again.

1. **Tune damage first.** Set `gPlayerDamageFactor` and `MaxPlayerDamage` for the mode so that a typical pursuit with a few rams uses about a third to a half of the damage budget. The car then needs repair every two or three calls, not after each one. [Damage scaling](../src_rebuild/Game/C/car_damage.c)
2. **Repair costs shift time.** Each city has one or two repair points, a police station or a garage, marked in the world. The player drives in, waits a few seconds and gets a fully repaired car. Calls that arrive meanwhile are missed or handled by NPC patrols. The choice is "risk another pursuit on a damaged car, or lose a few minutes". A repair resets the car's damage values, its impact dents and its lamp damage.
3. **A wrecked car does not end the shift.** When damage reaches the limit, the current call fails with a rating penalty. The player restarts at the nearest station in a new car and loses shift time.
4. **Later: switch cars on the scene.** In **Take a Ride**, Tanner can already leave his car and enter another stopped vehicle. In Patrol he could take a stopped NPC patrol car at a roadblock or an accident scene. Open questions:
   - what happens to the wrecked car (handed to the NPC or removed);
   - how to keep a scene from losing its car mid-stage;
   - civilian cars would have no siren.

Avoid:
- automatic repair between calls;
- an indestructible patrol car.

Both remove the cost of ramming.

## Presentation in VR

- **Dispatch speaks.** Reading text while driving in a headset is hard. Use `CopSay` lines where they fit, with short text as a backup.
- **Targets are marked in the world** with a beam of light, flashing lights or a smoke column. The map is secondary.
- **Comfort.** Long ramming chases are the main source of motion sickness. Give every pursuit more than one way to stop the target.

## Calls

### Pursuit of a stolen car

The core call. Pursuit already provides a fleeing car and wreck-to-stop. Ramming must not be the only way to win:

- box the car in against the kerb;
- drive it into an NPC roadblock;
- follow dispatch hints such as "heading north".

### Response with a time branch

A plain "reach the scene in time" call is a checkpoint race with a new label. Time should change the outcome instead of failing the call:

- **arrive early:** the suspects are caught at the scene;
- **arrive late:** the suspects are leaving and a pursuit starts.

### Escort

Escort missions frustrate players: the AI drives at the wrong pace, gets stuck or crashes, and the player loses through no fault of their own. Driver 2's traffic AI was not built for this. Two safer forms:

- **The player leads.** The escorted car (an ambulance, a cash van) replays the player's path instead of planning its own route. Attackers try to ram it.
- **No escorted car.** The player drives a detainee to the station, and accomplices try to intercept.

### More calls

| Call | Summary | Built from |
| --- | --- | --- |
| Traffic stop | A reckless driver runs a red light. The player follows with the siren on for a few seconds and the driver pulls over. | `weaving`/`crossing` events + `beginTrafficStop` with the player as the patrol |
| Stop gone wrong | The driver who was pulled over takes off. | Continues the traffic stop. A surprise without new systems. |
| Drunk driver | Weaves between lanes. It must be boxed in, not rammed. | `weaving` + a ramming penalty |
| Split getaway | Two cars split at a junction. Dispatch may or may not say which one has the money. | Two escape targets, if the car pool allows |
| Alley shootout | The player arrives and the shooters drive off. | `alleyShootout` → pursuit |
| Secure a scene | Park with lights on so the car blocks the lane before an accident or spilled cargo. | `accident`/`spill` + a zone check |
| Intercept | NPC patrols are already chasing a suspect. The player must reach a junction and block it in time. | NPC chases from street events |
| Tail | Follow a suspect with the siren off without being noticed. | Proximity car target |
| Find the stolen car | "A red saloon somewhere on this block". The player looks among parked cars. Looking around suits VR. | `parkCar` + distinct body colours |
| Ambulance escort | The player clears the way and the ambulance follows their path. | "Player leads" escort + yielding traffic |
| Urgent delivery | Blood or evidence with a timer and a damage limit. | Damage limits as in Driver 1 missions |
| Street racers | Two or three racers. Catch at least one. | Several escape targets |
| False call | Nothing at the scene. Used rarely, to keep calls unpredictable. | Point target only |
| Suspect flees on foot | Abandons the car and runs. | Expensive: on-foot pursuit in VR and fleeing pedestrian AI. Deferred. |

## Constraints

- **Car pool.** There are 20 gameplay car slots, and the simulation runs only near the player. A fleeing car, NPC patrols, street events and dense traffic can exhaust them. During a call:
  - pause new street events;
  - thin out traffic;
  - make each call reserve the slots it needs before it starts.
- **Out-of-range targets.** A target that gets too far from the player leaves the simulated area. Treat this as "suspect lost", as Driver 2 pursuits do, rather than keeping a car simulated outside the window.
- **Replays.** Call generation must come from the ride seed and be stored in the replay header, like street events.
- **Tuning first.** Tune radii, timers and limits before adding new mechanisms.

## Implementation order

1. The base mode:
   - the **Patrol** menu item and patrol car;
   - siren and lights;
   - no felony against the player;
   - yielding traffic;
   - dispatch voice and world markers;
   - the shift timer and summary;
   - damage tuning, repair points and the restart after a wreck.
2. Three calls built from existing parts:
   - pursuit of a stolen car;
   - traffic stop;
   - response with a time branch.
3. Stop gone wrong and intercept.
4. Scene securing, tail and the search for a stolen car.
5. Escort, starting with "drive the detainee yourself".
