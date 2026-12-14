# REDRIVER: VR ENHANCED for Meta Quest 3

The desktop and headset use the same enhancements. [Shared settings, source and resource guide](../docs/enhancements.md)

The standalone OpenXR port opens Driver 2’s original main menu from the game disc. Move the left Touch thumbstick to navigate, press **A** to select and **B** to go back. **Undercover**, **Take a Ride** and **Driving Games** each open a choice between **Driver 2** and **Driver 1**. Under **Take a Ride → Driver 2**, choose a city, the time of day and a car. **Driving Games → Driver 2** offers Pursuit, Getaway, Gate Race, Trailblazer, Checkpoint and Survival in all four cities. Choose **Undercover → Driver 2 → New Game** to start **Surveillance tip off** in Chicago. The two opening films play from disc 1, with their original audio and the installed subtitles. Press **A** to skip the current film or scripted in-engine cutscene. The in-engine scene plays in stereo, then hands control to Tanner.

Sit facing forward when the city loads. Turn or lean to look around, steer with the left Touch thumbstick, squeeze the right trigger to accelerate and the left trigger to brake or reverse. Both pedals respond to how far you squeeze. A new profile starts in chase view. The game remembers your last driving view for the next ride. Press **B on the right Touch controller** to cycle through chase, bumper and driver-seat views. From the driver seat you can see your car’s bonnet through its original windscreen opening. Lean to look around a pillar or turn your head to look through a side window. While driving, hold the **right thumbstick** left or right to look to that side, or down to look behind. Release it to face forward. Press **Y on the left Touch controller** to sound the horn. You can look around in every view.

Press and hold the **left thumbstick** while tilting it sideways for **Fast Steer** in either game. At full tilt the front wheels turn about 40° with Fast Steer and 20° with normal steering.

Hold the **left grip** for a burnout in either game. In the Driver 1 garage, wait for the timer to start, then hold the left grip from a stop until **Burnout** turns green. The car accelerates on its own. The **right grip** applies the handbrake and takes priority if you squeeze both grips.

For **Reverse 180**, leave room behind the car and reverse straight back at full trigger for about two seconds. Turn the stick fully left or right, then release the trigger just after the car starts to turn. Keep steering through the spin and leave the handbrake off.

Each game uses its own vehicle handling. ReactPhysics3D simulates loose street furniture against cars, nearby buildings, the road and other dislodged objects. A knocked-over prop stays where it settles for the rest of the ride and can be hit again.

Open **Options** on the main menu to toggle graphics, street scenery, events, background traffic, ambience, impact dents, smart traffic and busy streets for both games. The port saves each change. Draw distance, detailed cars and the driver-seat camera are always available.

After a story mission, select **Continue** on the original **Mission Complete** screen to advance. Driver 2 carries the mission state into the next assignment and writes a checkpoint in the app’s files. **Undercover → Driver 2 → Load Game** resumes at that checkpoint. **Replay Mission** and **View Cutscenes** use the original unlocks. On the result screen, **Save game** saves the checkpoint again, **Film Director** opens the replay editor and **Quick Replay** plays back the run. **Save replay** creates a numbered Chase recording under **Replays**. Use the left stick and **A** in the director, or **B** to return to the result.

Stop the car and press **X on the left Touch controller** to get out. The on-foot camera defaults to a view behind Tanner. The game saves your on-foot view separately from your driving view. On foot, the left stick moves Tanner in the direction you push relative to your view. Tilt it gently to walk or fully to run. Flick the right stick sideways to turn the camera 30 degrees. Approach the side of a stopped car and press **X** again to get in. Tanner stays in the car throughout Driver 1 story missions. Driver 2 uses its original vehicle and mission restrictions. **B** also switches between first-person and third-person views on foot.

The main menu, movies and pause panels follow head turns and leans with a short delay and stay level when you tilt your head. Press **Menu on the left Touch controller** to open the original pause menu. Use the left stick to navigate, **A** to select and **B** to go back. You can resume, show the full map, adjust sound and music volume, restart or exit. During a scripted scene the menu also offers **Skip Cutscene**. The full map has an opaque background. Pan with the left stick and press **X** to toggle its rotation. Restart and Exit open the original confirmation screens.

Turn on **Debug menu** using the last row in **Options**. Its **FPS counter** switch displays the current frame rate during gameplay. During a story mission in either game, click the **right thumbstick** to open the debug menu. Choose **Reset damage**, **Reset felony** or **Reset timer** with the left stick and press **A**. A countdown returns to the time allowed for the current stage. A stopwatch returns to zero. The timer row shows **--:--** when there is no active timer. Reset felony also works on foot in Driver 2. During a chase, choose **Deplete target health** and press **A** to deal the damage required by the current objective. Press **B** or click the stick again to resume.

Click the **right thumbstick** during a free ride to pause and open the debug menu. Move the left stick up or down to select **City**, **Time of day**, **Weather**, **Spawn** or **Police**, then left or right to change its value. Choose any Driver 2 city or an installed Driver 1 city. The time settings are dawn, day, dusk and night. Los Angeles always uses night lighting. Pedestrian Gallery follows Cabin Test in the city list. Press A to enter, A and X to visit the next and previous exhibits, and B to reload the original ride. The weather choices are Clear, Rain and Wet. Rain brings falling drops, lightning and thunder. The **Spawn** row offers the default city start and the original Pursuit, Getaway and Gate Race starts for the four original cities. Chicago also offers a **Facade block** start. Each imported city uses its own road start. Police are on by default. Set **Police** to **Off** for a ride without patrols, pursuits or roadblocks. Press **A** to start a new ride with those settings, or press **B** or click the **right thumbstick** to resume the current ride. Select **Main menu** to leave. During a driving game, clicking the **right thumbstick** opens a pause menu with restart and exit. At the result screen, press **A** to retry or **B** for the main menu. Qualifying scores are saved to the original local records table.

**Cabin Test** is available only under **Debug menu → City**, just after Rio de Janeiro. Choose **Start car** and press **A** to load a marked test area in Chicago. Bays 1–3 hold three different cars, bay 4 a police car, bay 5 a van and bay 6 a school bus. Press **X** to get out, walk to another vehicle and press **X** to get in. The white ticks down the aisle are one metre apart at the first-person VR scale. Traffic and patrols are off. The test starts in first person and leaves your saved camera choices unchanged. Select another city in the debug menu to return to free driving.

In each camera view, Damage and Felony appear at the upper left and the minimap at the lower right. The map rotates with the car, and the arrow marks your position.

Close passes make a directional rush of air. A wall scrape produces a coarse rasp, while rubbing two car bodies together excites a metallic rattle. The sound follows the sliding speed and pressure at the point of contact. Sustained scrapes throw sparks and pulse the controller on that side. Side hits pulse the corresponding Touch controller and head-on impacts pulse both. Harder hits last longer, even after the motor reaches full amplitude. Both controllers respond to the force of a landing. Nearby police light bars, headlights, tail lights, brake lights, turn signals and reversing lights illuminate cars, shopfronts and pavement. Headlights follow the pitch and direction of each vehicle, and each damaged lamp dims or goes out independently. Street lamps cast light downward, traffic signals cast their current colour, and burning engines light their surroundings as the flames flicker. A separate budget for nearby vehicle signals keeps their reflections visible on streets with many lamps. Turn signals flash amber at the front and rear on the indicated side. Sunlight reduces the spill from the signal lamps onto the road.

Open water in the city renderer is opaque and reflects the original panorama. Banks and bridge decks write depth before the water is shaded. Looking down brings out the water colour and small sunlit crests. Chicago's river meets the retaining walls beneath the drawbridges and slopes into the lake at the sandy beaches. Havana's sea meets the foot of its waterfront walls. Las Vegas and Rio retain their original water geometry.

Trees and palms use three intersecting, double-sided sheets with the original foliage and trunk textures. Each tree keeps its orientation as you turn your head or drive around it. In dry daylight, buildings, street lamps, traffic poles, trees and nearby cars cast shadows in the direction of the city's sun. A second, lower-resolution shadow map keeps buildings casting shadows across the 320 m city view, with a blended transition near the car. At night, each street lamp lights the road, cars and façades from its original position throughout the 320 m view. The detailed road surfaces and lane markings are lit the same way in the headlights and down the street. A car's shadow follows its body and wheels as it turns or rolls, including in first-person view.

The debug menu’s **Facade details** switch enables recessed windows and doors and projecting architectural details in the supported cities of both games. It defaults to off. The sun maps include the structural relief and omit balcony rails, external stairs and awnings.

Ambient pedestrians pause at storefronts and along the waterfront. Havana can stage pairs facing each other, and Las Vegas can stage people waiting at casino entrances. The generator checks nearby sidewalks in every direction. The original chair markers supply seated pedestrians in parks.

Free rides, driving games and story missions generate leaves, paper and wrappers beneath trees, beside kerbs and around shops and service entrances. Wind bends the crowns, and passing vehicles lift loose litter. Birds on grass and along the waterfront scatter at a fast approach or a horn. Each new ride gets a fresh layout. Overhead wires sway between their attachments in Rio and Havana. In Chicago, the same wind moves cable spans strung between the original traffic signals and street lamps. The original Chicago airfield plane occasionally crosses the sky with a fading trail in each city. Harbour launches leave widening wakes on the Chicago River and lakefront, off Havana and along the Rio waterfront. Surf follows the Havana seawall and the sandy ocean shore in Rio. Parks, shops, industrial areas and busy roads have distinct ambient recordings that fade with distance. Casino entrances in Las Vegas and moving elevated trains in Chicago have directional sound.

Entering or restarting a ride, story mission or driving game clears tyre marks and restores the street furniture for the destination city. Resuming with **B** preserves both. Tyre marks last throughout the ride, including when you revisit a street. The game saves them in `quest-tracks-v1` for the duration of the current ride.

## Build on Linux

Use JDK 17 or 21, Android SDK Platform 36, NDK 29.0.14206865 and SDK CMake 3.22.1. Set `ANDROID_HOME` to the SDK installation or set `sdk.dir` in `quest/local.properties`. From the repository root run

```sh
cd quest
./prepare.sh
./gradlew :app:assembleDebug
```

The APK is written to `app/build/outputs/apk/debug/app-debug.apk`. The preparation script verifies the source archives and OpenXR loader. It needs curl, sha256sum, tar, unzip, xz, GNU make and flock.

## Install the game data and start the drive

1. Enable developer mode, connect the headset by USB and allow USB debugging. From the repository root, install the APK with `adb -d install -r quest/app/build/outputs/apk/debug/app-debug.apk`.
2. Copy both Driver 2 PlayStation data tracks and optionally the US Driver track to **Downloads** on the headset. Extract archives first. Pick the BIN, IMG or ISO data file. A raw Mode 2 track preserves movies and speech. A 2,048-byte ISO retains gameplay and music.
3. Launch **REDRIVER: VR ENHANCED** from the headset library. Choose **Select Driver 2 discs**, then select one or both images. The importer identifies the discs in either order. After installing disc 1, choose **Select Driver (USA)** to add the first game. The library shows import progress, errors and installed discs.
4. Choose **Play**. Reopen the app from the headset library to import another disc. Installed games and saves survive APK updates.

At every launch the disc library asks the GitHub API for the latest release (`/repos/zobnin/redriver-vr-enhanced/releases/latest`, drafts and pre-releases excluded). It compares the tag with the installed `versionName` and offers a newer APK. The download is checked against the asset's SHA-256 digest, or the attached `.apk.sha256` file, and handed to the system installer through `PackageInstaller`. When every disc is installed, the library waits up to 4 seconds for the answer before it starts the game. **Skip this version** hides that release until a newer one appears. A release must attach the APK, and its tag must be higher than the previous `versionName`, for example `v0.3.0` for version 0.3.0.

If the system picker is unavailable, launch the app once, copy the images by USB into `Android/media/io.github.opendriver2.quest/Discs`, then press the relevant selection button. Pick a filename from the list, or choose **Browse device files…** to open the system picker.

The US PlayStation Driver disc adds Miami, San Francisco, Los Angeles, New York and the bonus city Newcastle. Open **Take a Ride → Driver 1** to choose an imported city. The time of day is fixed in Los Angeles. **Driving Games → Driver 1** offers Pursuit, Getaway, Cross Town Checkpoint, Trail Blazer, Survival and Dirt Track. Under **Undercover → Driver 1**, select **New Game** for the parking garage interview or **Continue** to return to the last job or answerphone. During the interview or after a failed attempt, choose **Skip garage** to save and take the first call for **The Bank Job**. Each campaign has its own save. After completing Driver 1, **Replay Mission** lists the interview and story jobs by city. A job with later stages, such as **Case for a Key**, continues through them and the films between them, as it does in the story. If it exists, **New Game** opens a confirmation with **Keep saved game** selected. Reimport the Driver disc once when upgrading a city-only installation. A raw BIN includes the original story movies and phone recordings. The importer installs the levels, scripts and media in app storage. The APK contains the importer code. The current desktop command and the Android document-URI API are described in the [disc and import notes](../docs/driver1-formats.md).

On a split edition, the story mounts the second image at the disc change. The front end reads mission, cutscene and district names from the disc. The port supplies English controls and HUD labels when a loose language pack is absent. Existing PC language packs and optional extras can still be used.

A complete working PC installation can also supply the same directory tree. Keep its filename case, language files and relative paths. Keep converted music if present. The Quest player reads the original STR films and XA dialogue tracks from the raw disc image. Extracted XA WAV files from a PC installation also work. The engine writes its log and profile under the app's files directory.

The main camera draws city scenery out to 320 m in both games. Cabin mirrors use a shorter 26-cell radius. The renderer indexes the level once per ride, including map regions outside the gameplay streaming window. Roads, parks, trees, riverbanks and water cover the same area as the buildings. Connected wall and roof sections enter together once their footprint is inside the covered area. Chicago's distant bridge decks follow the current lift angle. The GPU draws repeated models in batches using the original geometry and a mipmapped atlas of the level textures. Active game vehicles use their original bodies, dented panels and separate wheels out to 320 m. Distant cross traffic uses resident civilian car models on the original driving lanes. Cars cross between buildings and travel toward or away from you along distant blocks. They use the original lane directions and traffic-light phases. Routes start behind a corner or beyond the city draw distance, and take the driver’s approach into account when choosing an exit. At night you can see oncoming headlights and receding red tail lights. These background cars have no collision bodies or AI slots. Nearby vehicles, pedestrians and prop physics still follow the game's simulation.

## First headset check

On a Quest 3, the prototype loaded Chicago from the disc image and submitted separate 1680 × 1760 views for each eye. The runtime reported about 72 FPS over a 30-second sample after loading. Vehicle dynamics, traffic decisions and recorded controls share the original 30 Hz simulation. Each headset frame interpolates vehicle and camera poses between game ticks. Tanner’s movement on foot and loose street furniture use 72 Hz physics. A headset playtest confirmed driving and police pursuits.

To check a new build, turn your head while stationary and lean sideways to check the parallax of a nearby car. Drive a block, brake, then turn at the intersection. Open the Quest system menu and return to the ride. To see when the game submits its first stereo frame, run

```sh
adb -d logcat -s REDRIVER2-VR SDL 'AndroidRuntime:E'
```

## Start a Driver 1 story stage directly

To test one job or stage without the menus, start the game with the `questDriver1Stage` extra. Give the story script number. For a stage that continues where the previous one ended, also give the car's X, Z and heading. The stage runs as a replay: it continues through the job's later stages and does not change the saved campaign. For example, this command starts the boat chase in **Case for a Key** at the exchange point.

```sh
adb -d shell am start -S -n io.github.opendriver2.quest/.DriveActivity --es questDriver1Stage "'47 121652 13861 0'"
```

On Linux, pass the same values with `-driver1-stage`, for example `../build/redriver2 -nointro -driver1-stage 47 121652 13861 0`. Scripts 0–43 are the listed jobs. Scripts 44–55 are later stages; the ladder never runs script 52. [Story dispatcher](../src_rebuild/driver1/runtime/story.cpp)

## Measure driving performance

Wear the headset and keep the game in focus for the entire benchmark. With the APK and game data installed, run these commands from the repository root using Python 3.9 or later and ADB.

```sh
python3 quest/tools/benchmark.py run --scene chicago-day --scene havana-dusk --out /tmp/quest-baseline
# Install the candidate APK, then repeat the same routes.
python3 quest/tools/benchmark.py run --scene chicago-day --scene havana-dusk --out /tmp/quest-candidate
python3 quest/tools/benchmark.py compare /tmp/quest-baseline /tmp/quest-candidate
```

Each run starts a fresh automatic drive. By default, the runner drives daylight Chicago and dusk Havana three times each using the current graphics settings (`full`). Use `--repeats N` to change the number of drives per scene and effect. With Driver 1 installed, `--scene` also accepts `miami-day`, `frisco-day`, `la-night`, `newyork-day` and `newcastle-day`. If USB and Wi-Fi are both connected, the runner uses the single USB device. With multiple USB devices or multiple wireless devices and no USB headset, select one using `--serial SERIAL`.

To investigate differences between launches, use one route and compare the configured renderer with and without GPU timing queries. This example alternates the two modes over five fresh app processes each. The Havana `-chase` routes use the rear camera on the same street. Compare `havana-dusk-chase` and `havana-late-dusk-chase` for early twilight and the period after the city lights switch on. The start and end records include the light switch and sky clock. Use `havana-dawn-chase` for sunrise. The `havana-dusk-seat` and `miami-day-seat` routes use the driver’s seat to check the cabin, windscreen opening and mirrors in both eyes.

```sh
python3 quest/tools/benchmark.py run --scene havana-night-chase --effect full --effect full-runtime --repeats 5 --system-load --out /tmp/quest-repeats
```

The report includes the range of whole-drive FPS and submission intervals longer than 1.5 display periods at 72 Hz. Each `GAPS` record lists frame number, world X, world Z and interval in nanoseconds for each delayed submission. With `--system-load`, Android process CPU samples use the device clock and can be matched to the measured interval between `START` and `END`. The thermal and battery snapshots bracket each launch. GPU utilization and clocks come from the game's own VrApi records.

If tracking or Guardian interrupts a series, restore focus in the headset and resume the saved schedule.

```sh
python3 quest/tools/benchmark.py run --resume --out /tmp/quest-baseline
```

Resume checks the headset and the installed APK SHA-256. It revalidates completed drives from their raw logs, reuses the original scene order and repeat count, and writes each retry in a new attempt directory. A completed report stays intact. If the live ADB stream loses GPU samples, the runner saves the Android log buffer for the same process as `logcat-buffer.txt` and verifies its sample count. The drive summary names the log used for the measurement.

To compare effects in the same build, record the reference and the effects of interest together. The runner rotates their order across repetitions and stops the game when finished.

```sh
python3 quest/tools/benchmark.py run --effect full --effect no-ocean-waves --effect no-water-detail --out /tmp/quest-water
python3 quest/tools/benchmark.py effects /tmp/quest-water --baseline full
```

For a same-APK comparison on the Havana waterfront, combine `--scene havana-late-dusk-chase` with `--effect full` and one of `--effect no-disc-cache`, `--effect blended-water` or `--effect low-foveation`.

The `effects` command prints one row per scene and effect with paired differences in stereo FPS and whole-frame GPU time. Add `--details` for individual passes. The available effects are

| Effect | Change during the drive |
| --- | --- |
| `full` | Use the configured renderer settings as the baseline. |
| `full-runtime` | Use the same renderer and route with GPU timing queries disabled. |
| `no-grade` | Disable city colour grading. |
| `no-haze` | Disable distance haze. |
| `no-grade-haze` | Disable colour grading and distance haze together. |
| `no-local-lights` | Disable shading from local light sources. |
| `no-sun-shadows` | Skip sun-shadow sampling while generating the shadow maps as usual. |
| `no-water-detail` | Simplify water ripples and reflections. |
| `no-ocean-waves` | Disable waves on the ocean backdrop and retain the reflected skyline colour. |
| `no-disc-cache` | Decode indexed PlayStation textures through the original palette shader. |
| `blended-water` | Draw translucent water before the opaque city to measure the combined cost of blending and draw order. |
| `low-foveation` | Apply the low OpenXR foveation profile to both eye swapchains when supported. The HUD retains its full resolution. |

Each output directory contains device and APK information, the raw log for every drive, stereo FPS, distance travelled and median and 90th-percentile GPU times in milliseconds. Stereo timings combine the two eyes of the same frame. Whole-frame and pass timings are sampled independently. VrApi statistics are included when available. The comparison prints the median baseline, candidate and paired difference across matching repeats. Comparisons check eye resolution and the recorded facade, skyline, distant-scenery and texture-filtering settings. Each drive also records the four environment percentages from `[enhancements]` (`treeVariation`, `streetDensity`, `eventFrequency` and `ambienceVolume`). Comparisons require matching values, and every repeat of a given route and effect must use the same configuration. Captures made before these four controls were introduced use the historical value of 100 for each one. A capture containing only some of the four values is incomplete.

The runner flags a difference of more than 2,048 world units between start, midpoint or end positions when both runs include that checkpoint. Its drift report uses the Driver 2 scale of 256 units per metre for every city. The same threshold corresponds to about 5.5 m in Driver 1. The game uses each city's own scale for the total distance travelled. A positive FPS difference means more frames were submitted. A negative GPU-time difference means that pass finished sooner.
