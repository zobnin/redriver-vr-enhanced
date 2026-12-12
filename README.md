# REDRIVER: VR ENHANCED

REDRIVER: VR ENHANCED is a source port of the PlayStation games **Driver** and **Driver 2**, built on REDRIVER2. The aim is to preserve how the originals feel to drive and how demanding their missions are, while updating the graphics, adding more activity to the streets and supporting VR.

The Linux desktop build (SDL) and standalone Meta Quest 3 build (OpenXR) share the same simulation. On Quest 3, the renderer sustains approximately **72 FPS in stereo** while vehicles, traffic and mission logic run at the original **30 Hz**.

Both **Undercover** campaigns are playable from start to finish, with separate saves. Each game retains its original vehicle physics, mission objectives, time limits and damage rules. **Take a Ride** and **Driving Games** are available for both games.

[![REDRIVER: VR ENHANCED video](https://img.youtube.com/vi/FafBt4-Owts/maxresdefault.jpg)](https://www.youtube.com/watch?v=FafBt4-Owts)

## Enhancements

- **Frame timing.** The renderer interpolates vehicle and camera poses between simulation ticks. Recorded controls are processed at 30 Hz, so display refresh rate does not change replay timing. A 30-second test in Chicago measured approximately 72 FPS at 1680 × 1760 per eye on Quest 3. Short drives in imported Driver cities measured 71–72 FPS at the same resolution. [Quest measurements and benchmark procedure](quest/README.md#first-headset-check) · [Driver city tests](docs/driver1-formats.md)
- **Model detail and draw distance.** The main view uses the highest-detail building and car models available on the discs throughout the 320 m draw distance. Cars have three-dimensional wheels and visible front and rear axles. Even distant vehicles retain separate wheels. Optional façade geometry adds recessed windows and projecting balconies.
- **3D trees and pedestrians.** Trees and palms have layered crowns that retain their depth from different viewing angles. Pedestrians have fully modelled, animated bodies. More pedestrians populate the streets, with activities specific to their surroundings. People fish along the waterfront, photograph landmarks, unload vans and wait outside Las Vegas casinos.
- **Traffic and random street events.** Background traffic follows lanes and signals across distant intersections. Random events change what a driver encounters on the same route. Spilled cargo leaves obstacles in the road, reckless drivers cut across junctions, and police pursue and pull over other motorists. [Street events](docs/city-simulation.md#traffic-incidents-and-displaced-props)
- **Object physics.** ReactPhysics3D simulates dislodged street furniture at 72 Hz. The impact point and relative velocity determine the initial impulse and spin. Loose objects collide with vehicles, walls, the ground and each other, and retain their positions for the rest of the drive. [Street object simulation](docs/city-simulation.md)
- **Impact dents.** Each hit dents the bodywork around the point of contact, on top of the original damage zones. A corner hit crumples that corner most, and side impacts push the doors in and bend the car. The dents are cosmetic: damage, handling and replays follow the original rules. Impact dents are on by default and can be turned off in **Options**. [Player settings](docs/enhancements.md#player-settings)
- **Smart traffic.** Civilian drivers each keep their own pace, brake before bends, keep a gap to the car ahead, overtake slow cars and move back to the right. At junctions they favour main roads, and stuck cars go round a standing car or back away from an obstacle. Mission cars, police and scripted street events keep the original driving, and each replay uses the traffic it was recorded with. Smart traffic can break some missions. It is off by default and can be turned on in **Options**. Turn it off if a mission does not play as expected. [Player settings](docs/enhancements.md#player-settings)
- **Busy streets.** Up to 20 civilian cars drive at once instead of 14, and up to 40 pedestrians walk instead of 30. Cars enter farther away, from about 76 m to 104.5 m in Driver 1 and from 64 m to 88 m in Driver 2. Pedestrians enter about 75 m away instead of 50 m in both games. Police, mission cars and recorded chase traffic keep the original distances, and each replay uses the setting it was recorded with. Busy streets can break some missions. It is off by default and can be turned on in **Options**. Turn it off if a mission does not play as expected. [City simulation](docs/city-simulation.md#traffic-incidents-and-displaced-props)
- **Dynamic lighting and shadows.** Headlights follow vehicle pitch and respond independently to lamp damage. Vehicle lights, street lamps and traffic signals illuminate nearby surfaces. In dry daylight, near and far sun shadow maps cover buildings, foliage, street furniture and moving vehicles. [Rendering notes](docs/enhancements.md)
- **Weather and water.** Lightning illuminates the city during storms. Open water reflects the city panorama, and passing boats leave wakes.
- **On-foot controls.** Tanner now moves in the direction you push the stick relative to your view. Tilt it slightly to walk or fully to run. In **Take a Ride**, Tanner can leave his car and enter another stopped vehicle in either game. Driver story missions keep Tanner in the car, and Driver 2 applies its original mission restrictions.
- **VR views and controls.** Cockpit, bumper and chase views support head rotation and positional tracking. The cockpit includes rear-view mirrors. Touch controllers provide analogue steering and pedals, with directional haptics for impacts and scraping. [Quest controls](quest/README.md)

## Platforms

REDRIVER: VR ENHANCED has been tested on **Linux** for flat-screen play and **Meta Quest 3** for standalone VR. Both builds include both games.

Windows support is retained through the Visual Studio project generator. Building and running this port on Windows have not been tested. [Windows setup script](windows_dev_prepare.ps1)

## Build and run on Linux

Build the desktop version and the disc importers using the [Linux build instructions](docs/enhancements.md#build-and-run-on-linux). From the repository root, import both Driver 2 PlayStation discs. To add the first Driver, also run the second command with the US PlayStation image.

```sh
build/driver2-import data "/path/to/Driver 2 Disc 1.bin" "/path/to/Driver 2 Disc 2.bin"
build/driver1-import "/path/to/Driver (USA).bin" data
```

Start the game from the data directory. Use the arrow keys to steer, accelerate and brake, **C** to change camera and **Esc** to pause.

```sh
cd data
../build/redriver2 -nointro
```

## Install on Meta Quest 3

1. **Install the APK.** Enable Developer Mode for your headset in the Meta Horizon mobile app. Connect the Quest to your computer with a USB data cable and allow USB debugging inside the headset. With Android SDK Platform Tools installed, run the following command from the directory containing the APK. [Meta's device setup guide](https://developers.meta.com/vr/documentation/android-apps/enable-developer-mode/) · [Build the APK from source](quest/README.md#build-on-linux).

   ```sh
   adb -d install -r app-debug.apk
   ```

2. **Copy your PlayStation disc images to the headset.** Allow USB file transfer and copy both Driver 2 discs into the `Download` folder in Quest internal storage. To add the first Driver, include the US PlayStation disc (`SLUS_008.42`). Extract any archives first. The importer reads BIN, IMG and ISO data tracks. Use a raw Mode 2 BIN or IMG to keep the original movies and recorded dialogue. A 2,048-byte-sector ISO retains gameplay data and music.
3. **Select the discs on the Quest.** Open **REDRIVER: VR ENHANCED** under **Unknown Sources** in the headset library. Choose **Select Driver 2 discs**, open **Downloads** and select both images together or one at a time. The importer recognises them in either order. Once Driver 2 disc 1 is installed, **Select Driver (USA)** becomes available. Importing the first game's cities and story can take a few minutes.
4. **Choose Play.** The disc library shows which discs are installed. You can reopen it from the headset library to add the first Driver later.

**Updates.** At launch the app checks the latest release on GitHub. When a newer version is out, it offers to download and install it: choose **Update**, **Later** or **Skip this version**. Allow installs from this app if the headset asks, then confirm the system installer. Imported discs and saves are kept. Without a network connection the game starts after a few seconds as usual. The installed build must be signed with the same key as the release APK.

If the system file picker is unavailable, open the app once to create its disc folder. Copy your images into `Android/media/io.github.opendriver2.quest/Discs` over USB, then press the relevant disc selection button. The app lists the files in that folder directly. [Quest controls and settings](quest/README.md)

## Credits

**Reflections Interactive** developed the original Driver and Driver 2 games.

The **REDRIVER2 team** reconstructed the Driver 2 engine. **SoapyMan** led the reverse engineering and programming, **Fireboyd78** refactored and improved the code, and **Krishty** and **someone972** did early work on the game formats. **Gh0stBlade** wrote the emulator code that became the basis for PsyCross. **Ben Lincoln** contributed the tool *This Dust Remembers What It Once Was*, and **Stohrendorf** wrote *Symdump*. [REDRIVER2](https://github.com/OpenDriver2/REDRIVER2) · [PsyCross](https://github.com/OpenDriver2/PsyCross)

Special thanks to **E75**, the author of Redriver ReExtended. The first game's city importer builds on E75's work reading PlayStation levels, and the impact dents and smart traffic are adapted from the same project. [Redriver ReExtended](https://github.com/E75/Redriver_ReExtended) · [Driver disc format notes](docs/driver1-formats.md)

The port uses recordings from OpenGameArt for its park, shopping district and avenue ambience (Gregor Quendel), factory ambience (yd) and gunshots (Vincent Sevedge, credited as Tabasco). [City ambience](https://opengameart.org/content/free-general-ambience-sounds) · [Factory ambience](https://opengameart.org/content/factory-ambiance) · [Gunshots](https://opengameart.org/content/gunshot-sounds)

Pedestrian conversations use original lines voiced with Piper's LibriTTS-R model. The wind in the trees, bicycle bell, door latch and cart rattle were synthesized for this port. [Audio credits, licences and edits](data/assets/districts/CREDITS.txt)

The code for this port and its enhancements was written with the help of **OpenAI Codex**.
