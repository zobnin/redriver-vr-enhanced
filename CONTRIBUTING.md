# Contributing to REDRIVER: VR ENHANCED

## Report a bug

Include the build or commit, the platform (Linux or Meta Quest 3), and the game (Driver or Driver 2). Describe what you expected, what happened, and the shortest sequence that reproduces it. For a mission bug, give the mission name and a landmark or event that identifies the moment. “The target turns sideways when I catch up to it in *Steal the Keys*” gives someone else a specific interaction to test. [Bug report template](.github/ISSUE_TEMPLATE/bug_report.md)

## Build and test a change

Linux and Quest share the simulation, so the desktop build is a good starting point for gameplay fixes. Install the Linux build dependencies, then run these commands from the repository root. [Linux build prerequisites](docs/enhancements.md#build-and-run-on-linux)

```sh
./tools/prepare-enhancements.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

To try a change in game, import your own PlayStation discs and launch the desktop executable from `data/`. Keep disc images and extracted game assets out of patches. [Disc import and launch instructions](README.md#build-and-run-on-linux)

For changes to head tracking, Touch input or stereo rendering, check the affected interaction on a Quest 3. For a performance change, compare the same route and settings before and after the patch. [Quest build and installation](quest/README.md#build-on-linux) · [Headset benchmarks](quest/README.md#measure-driving-performance)

## Find the relevant code

- Driver 2 mission logic, vehicle handling and AI live in [the game engine](src_rebuild/Game/C). The first Driver has [its own runtime and disc converter](src_rebuild/driver1).
- The two games share [rendering, audio and presentation](src_rebuild/enhancements). Both advance cars and replay inputs at 30 Hz. Keep gameplay updates on simulation ticks so a change in display refresh rate preserves replay timing. [Architecture and timing](docs/enhancements.md#ownership-and-timing)
- For windowing, controllers or headset behaviour, start with the platform code. [Linux SDL](src_rebuild/platform/SDL) · [Quest OpenXR](quest/native)

## Open a pull request

Describe the player-visible change or developer problem, link the issue if there is one, and list the checks you ran. For a gameplay fix, say which mission or route you tried and what happened after the change. For a visual fix, a pair of screenshots from the same viewpoint helps reviewers compare the result.
