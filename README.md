# StarshipSimulator

Walk around inside space habitats (O'Neill cylinders, Bishop rings, starships), look out the windows or up at
the land overhead, and see an astronomically accurate sky. The goal: help people picture a positive future in
space that we could actually build, with the real physics of spin gravity (Coriolis drift, gravity that fades
toward the axis) and real stars and planets outside.

**It opens on *After Rain*:** the shore of a lake just after a shower, in a cylinder four kilometres across. Look
up, and there is a second lake overhead with a forked island. Press **J** to cross to it, land, and look back at
where you were standing. Keys 1 to 5 are the composed views; any movement key gives you the controls. Notes on how
it is made and what is still rough are in `AFTER-RAIN.md`. Every other habitat that comes with the program (Island
Three, Kalpana One, Island One, the Stanford Torus and the Coriolis Playground) has its own lakes, towns, railways,
views and crossing, on the same keys: choose one in the gallery (Tab), or with `--scenario`.

**Up close:** in Kalpana One, key 6 puts you in the shallows among the bulrushes where the railway runs along a crag,
a few seconds before a train. Hold Ctrl to crouch. Notes on that, on photo mode, on what it all costs and on what is
still rough are in `UP-CLOSE.md`.

**Island Three (M7: share the vision).** Walk the valleys of Gerard O'Neill's Island Three, an 8 km wide, 32 km long
cylinder at the Earth-Moon L5 point: farmland curving up overhead through blue haze, three window strips, three
mirrors bringing in the sunlight, mountain ramps at one end and a dome at the other. The physics is real:
gravity comes from spin (and fades as you climb toward the axis), jumps and thrown balls drift from the Coriolis
force.

Outside the windows is the real sky of any date you choose: 25,000 stars from the HYG catalog, NASA's Milky Way,
the planets, and Earth (two degrees across, with its phases, clouds and city lights at night) and the Moon, all
at their true positions, sweeping past as the habitat turns every two minutes. The mirrors swing through a day
schedule: morning, noon, sunset, and a night with the stars. Alongside flies the counter-rotating partner
cylinder, 80 km away. Press I to name the star or planet under the crosshair, B for binoculars. A habitat
editor lets you design your own cylinder and save it as a small TOML file.

The valleys are alive: a river meanders down each one, widening into lakes, between patchwork fields, meadows
and woods of 2.4 million trees (oaks, pines and riverside poplars) that cast soft shadows, as do the hills. The
land stays sharp from your feet to the far side 8 km overhead without popping as you move, and a colour grade
gives it the warm light of the 1970s habitat paintings (the "Painted colours" slider in the HUD).

Towns line the rivers: two dozen villages of plastered houses under terracotta roofs, with shuttered windows,
shops with striped awnings on tree-lined main streets, a square with a fountain and a hall with a bell tower,
stone bridges and a lamp-lit river front; farmsteads stand out in the fields. At night the windows and street
lamps light up. Everything is solid (Jolt Physics, in the habitat's spinning frame): you bump into walls and
trees, climb kerbs and steps, and can kick (E) the balls, crates, barrels, hay bales and cafe chairs lying
about; thrown balls bounce and roll, float on the water, and fall off course with the Coriolis force.

The habitat has weather and a year. A deck of cloud a few hundred metres up drifts with the wind, throws its
shadow on the land, and ends at a horizon of its own two dozen degrees above yours, so there is always a ring of
clear air under it through which you see the far side. It thickens and clears over the hours, rains (the drops
slant antispinward: Coriolis again), leaves the ground dark and wet, and lies as mist over the river on still
mornings. The mirrors run a year as well as a day, longer and shorter days by season, with spring blossom in the
orchards and whole woods turning gold in autumn. Flocks of birds wheel over the fields. And you can hear it:
wind, leaves, running water, rain, birdsong (crickets after dark), the murmur of a town and your own footsteps,
all synthesised on the fly rather than played from files.

The habitat is inhabited. People walk the streets of its towns, stand about the square and the market stalls
and sit on the benches, fewer of them out after dark and in the rain; you bump into them rather than walking
through. A railway runs in a ring down every valley on a ballasted track (walk aboard at a station, or T for a seat on the nearest train),
with a viaduct over the narrows of the lake; stand on a tram and it carries you along. The lines are engineered rather than draped
over the land: each alignment is smoothed until it could be built, the ground is cut and filled to
meet it with embankments and cuttings sloped at a constant angle, and where the land falls away the
track crosses it on a braced timber trestle. At the antisunward end a funicular climbs seven
kilometres of endcap ramp to the hub at the axis, where the spin gravity has all but gone. And there you can strap on a pair of wings (V): a real aerofoil in the habitat's own
air, which glides but cannot be kept up by muscle alone down in the valley, and which a fit person can climb on
near the axis — the oldest promise of an O'Neill cylinder.

The place explains itself. Press K for the almanac: seven pages on what this habitat is, in numbers and plain
words, worked out from the one you are standing in rather than quoted from a book — the drop of a dropped ball
is flown through the same free-flight code the ball itself uses. Guided tours (in the HUD, or `--tour 1`) fly
you around and talk: the whole place in five minutes, how the mirrors make a day, and what the sky outside is
doing; moving takes the controls back. F2 is photo mode: the whole world holds
its breath, wind and water and train and all, while you walk the camera round it, choose a lens and take a
picture made of many exposures; the small file saved beside it brings you, or a friend, back to that exact moment. The habitat editor (Tab) is the
whole file, not just the shape: valleys, endcaps, mirrors and the day they keep, terrain, rivers, woods, towns,
air, clouds, the length of the year, where in the solar system it flies and when the visit starts, with every
derived number updating as you drag and every problem spelled out before you can build it. The gallery lists
the habitats that came with the program and the ones you have saved, each a small TOML file; a determinism test
pins a whole generated world to a hash, so the file you send someone builds the same world on their machine,
whether that runs Linux, macOS or Windows. Next up, M8: more revolved worlds.

## Requirements
- To run it: a GPU with Vulkan (Linux, Windows) or Metal (macOS, where the shaders are translated from SPIR-V
  to Metal Shading Language as they load)
- CMake 3.28+ and Ninja
- A C++23 compiler:
  - Linux: GCC 14+ or Clang 18+
  - macOS: Xcode 16.3+ or its Command Line Tools (Apple Clang 17+)
  - Windows: Visual Studio 2022 17.7+ (MSVC) with the "Desktop development with C++" workload
- glslc (from shaderc, or on Windows the Vulkan SDK), and SDL 3.4 and GLM 1.0, which are downloaded and built
  when they are not installed

On Arch Linux:
```sh
sudo pacman -S --needed cmake ninja clang sdl3 glm shaderc
# optional: Vulkan validation layers (Debug builds), ccache, RenderDoc
sudo pacman -S --needed vulkan-validation-layers ccache renderdoc
```
On Fedora: `sudo dnf install cmake ninja-build clang glslc` (SDL and GLM are downloaded and built).
On macOS: `brew install cmake ninja shaderc sdl3 glm`. On Windows: Visual Studio 2022 (it brings
CMake and Ninja) and the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home) for glslc.
Dear ImGui, Jolt Physics (v5.6.0, built in double precision) and toml++ (header-only) are downloaded at configure
time; GoogleTest, SDL3 and GLM are used from the system when installed, otherwise downloaded too. The first
configure also downloads the sky data (about 52 MB: star catalog, Milky Way, Earth and Moon maps) into `build/_downloads/sky`; turn that off with
`-DSTARSHIPSIMULATOR_DOWNLOAD_SKY_DATA=OFF` (the app then shows placeholder stars). See `data/CREDITS.md`.

## Build and run
Linux and macOS:
```sh
cmake --workflow --preset dev          # configure + build + test, Clang Debug
./build/clang-debug/bin/StarshipSimulator
```

Windows, from a **Developer PowerShell for VS** (Ninja needs MSVC's environment; VS Code's CMake Tools and
Visual Studio set it up themselves):
```powershell
cmake --workflow --preset dev-msvc     # configure + build + test, MSVC Debug
.\build\msvc-debug\bin\StarshipSimulator.exe
```

Controls: click the view to capture the mouse (Esc releases it). J sets off on the habitat's guided crossing and
1 to 9 go to its bookmarked views, where it has them (every habitat that comes with the program does). Walk in at the train's doors
when it stands at a platform, about the car, and off again where you like; E sits down and gets up. T takes a seat on
the nearest train from anywhere, and gets off at once. WASD to move, Shift to run, Space to jump
(walk), rise (fly) or flap (wings), Ctrl held to crouch (walk) or descend (fly), F toggles walking/flying, V straps
on a pair of wings,
K opens the almanac (what this place is, in numbers), F2 is photo mode (below),
G throws a ball (its path is compared with the
same throw on a planet), E kicks whatever is in front of you, C toggles comfort mode (no Coriolis force on you), mouse wheel sets fly speed, Tab opens
the habitat editor, I names the star, planet or moon under the crosshair, B toggles binoculars, P pauses time,
comma and period slow down and speed up time (up to a day per second), F1 shows or hides the instruments, F5 reloads shaders,
F12 saves a screenshot to `screenshots/` in your data folder, and saved habitats go to `habitats/` there. The data
folder is `~/.local/share/StarshipSimulator/` on Linux, `~/Library/Application Support/StarshipSimulator/` on macOS
and `%APPDATA%\StarshipSimulator\` on Windows.

Photo mode (F2, from anywhere, also from a seat on the train or halfway across the valley) stops the wind, the
water, the clouds, the birds, the people, the train and everything loose. WASD, Space and Ctrl move the camera
(Shift faster), the mouse wheel changes the lens from 10 to 800 mm (as on a 35 mm camera), Q and E tilt it, R
levels it and 1 to 9 go to the habitat's views. Comma and period move the moment back and on by a quarter of a
second, and P lets the world run until you press it again. F12 takes the picture: the still scene is drawn up to
64 times, each through a slightly different part of every pixel, at up to four times the window's size. A long
exposure (star trails, lights in the dusk) needs the world to run, so L (or its tick in the panel, which F1
hides) sets it going. F2 again puts you back where you were, at the time it was, with the lens you had.

Beside every such picture is a postcard, a small `.toml` file with the habitat, the place, the lens, the light
and the moment. `StarshipSimulator --postcard FILE.toml` goes back there in photo mode; with `--capture` as well
it takes the picture again. `--time`, `--fov`, `--weather`, `--mirror`, `--quality` and `--size` given with it
change just that: the same picture at dusk, or a laptop's in high detail.

Useful options (`--help` lists all):
```sh
StarshipSimulator                                     # After Rain, on the shore
StarshipSimulator --journey 0                         # ... and set off across at once
StarshipSimulator --view blue_hour                    # one of its views (or shore, reveal, other_shore, crossing)
StarshipSimulator --view train                        # in a seat on the train
StarshipSimulator --scenario data/presets/kalpana_one.toml --view river_cut   # among the bulrushes (or far_bank)
StarshipSimulator --quality lighter                   # for a slower machine: fewer pixels, coarser shadows (or standard, high)
StarshipSimulator --scenario data/presets/island_three.toml   # three valleys; same views, and promenade
StarshipSimulator --view lookup                       # start looking up at the far side (or river, lake, ...)
StarshipSimulator --view town                         # on a town square (or street, rooftops)
StarshipSimulator --view tram                         # on a tram platform (or lift, hub)
StarshipSimulator --time 2045-06-15T23:00             # night (UTC; the habitat's day runs 06:00-20:00)
StarshipSimulator --look-at earth                     # look out of a window at Earth (or moon, jupiter, Vega, partner)
StarshipSimulator --time-scale 3600                   # an hour per second: watch the day go by
StarshipSimulator --mirror 30                         # hold the mirrors: 45 is noon, 90 sunset, more is night
StarshipSimulator --weather rain                      # hold the weather: clear, fair, cloudy, overcast, mist, rain, after_rain, storm
StarshipSimulator --mute                              # no sound
StarshipSimulator --scenario data/presets/kalpana_one.toml           # a short cylinder, a loop 1.6 km round
StarshipSimulator --scenario data/presets/island_one.toml            # a sphere, in its autumn
StarshipSimulator --scenario data/presets/stanford_torus.toml        # a wheel; the crossing flies along the tube
StarshipSimulator --scenario data/presets/coriolis_playground.toml   # a small, fast-spinning habitat
StarshipSimulator --tour 1                            # set off on a guided tour (1, 2, 3, or part of its name)
StarshipSimulator --panel gallery                     # open a panel at startup (editor, gallery, almanac)
StarshipSimulator --capture shot.png --capture-ui     # render, save a PNG, exit
StarshipSimulator --no-vsync --benchmark              # frame times over a fixed tour (use a Release build)
StarshipSimulator --no-vsync --benchmark --journey 0  # ... or over the guided crossing
StarshipSimulator --route up_close                    # ... or up close: a passing train, the shore, the land overhead
StarshipSimulator --postcard picture.toml             # back to where a photograph was taken, and when
```

`--route up_close` is the one to compare machines, settings and changes with: about 20 seconds along the same
600 or so frames every time, at 1920x1080 in Kalpana One and not held to the display. A train goes by, then the
camera is down at the water's edge (found from the ground, so it is there in every habitat), half a metre up, and
last it looks up at the land overhead. It prints the median, 95th
and 99th percentile frame times of each part and of the whole, the graphics card, the resolution and the
quality, whether anything held the frames back, and the graphics memory where `nvidia-smi` can say. Add
`--quality`, `--size` or `--scenario` to measure something else, and have no other copy running.

| Preset | Platforms | What it is |
| --- | --- | --- |
| `clang-debug`, `clang-release` | Linux, macOS | Everyday builds (Apple Clang on macOS) |
| `gcc-debug`, `gcc-release` | Linux | Everyday builds |
| `msvc-debug`, `msvc-release` | Windows | Everyday builds |
| `asan` | Linux, macOS | Clang Debug with AddressSanitizer + UndefinedBehaviorSanitizer |
| `tsan` | Linux, macOS | Clang RelWithDebInfo with ThreadSanitizer |
| `tidy` | Linux, macOS | Clang Debug running clang-tidy on every file; findings are errors |
| `coverage` | Linux, macOS | `cmake --workflow --preset coverage` writes `build/coverage/coverage/html/index.html` |
| `ci-gcc`, `ci-clang`, `ci-msvc` | as their compiler | Release builds with warnings as errors, as run in CI |

A preset exists only on the platforms it supports; `cmake --list-presets` shows the ones for this machine.
Each workflow preset (`dev`, `dev-msvc`, `ci-gcc`, `ci-clang`, `ci-msvc`, `asan`, `tsan`, `tidy`, `coverage`)
configures, builds and tests in one command. Separate steps: `cmake --preset <p>`, `cmake --build --preset <p>`,
`ctest --preset <p>`.

CI (GitHub Actions) builds and tests on all three: Linux (`ci-gcc`, `ci-clang`, `asan`, `tidy`), macOS
(`ci-clang`) and Windows (`ci-msvc`).

## Code layout
- `src/core`: habitat geometry, spin physics, procedural generation, scenario files, astronomy (time, positions,
  star catalog) and data decoding; no graphics dependencies, fully unit tested
- `src/physics`: rigid bodies and the player's body (Jolt Physics) in the habitat's spinning frame
- `src/render`: the SDL_GPU renderer and the ImGui layer
- `src/audio`: plays the soundscape through SDL's audio device; `src/core/audio` mixes it from the recordings in
  `data/sounds` (see [their credits](data/CREDITS.md))
- `src/app`: the executable (main loop, input, HUD)
- `shaders`: GLSL, compiled to SPIR-V at build time
- `data/presets`: habitat scenarios, one file each
- `third_party`: Astronomy Engine and stb, vendored

API docs: `cmake --build --preset clang-debug --target docs`, then open `build/clang-debug/docs/html/index.html`.
