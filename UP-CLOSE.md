# Up close: progress note

The brief is `Kalpana-Up-Close.md`. This comes after `AFTER-RAIN.md`, whose keys and views all still work.

## Launch

```sh
cmake --preset clang-release && cmake --build --preset clang-release
./build/clang-release/bin/StarshipSimulator --scenario data/presets/kalpana_one.toml
```

| Key | |
| --- | --- |
| **6** | the river cut: in the shallows among the bulrushes, a few seconds before a train |
| **7** | the same crag from across the water |
| **Ctrl**, held | crouch, and walk slowly: the world is quite different from down there |
| **F2** | photo mode: the world stands still, the camera does not |
| **1** to **5**, **J**, **T**, **F** | as before: the views, the crossing, a seat on the train, flying |

**The minute to have:** 6, hold Ctrl, wait for the train, then let go and look up as it passes.

**The shot in the brief** is view 6. Its place, lens, time, weather and the train's phase are the bookmark
`river_cut` in `data/presets/kalpana_one.toml`; the habitat's seed is 11. No picture came with the brief, so
this is the place that fits its description best, not a match to a photograph.

**Before this work:** commit `eddd3a9`.

## What is new

- **The river cut.** Rock in broken beds, with ledges, joints, lichen and a wet foot, where there was a painted
  slope. Bulrushes that stand in the water. A path of gravel. Turf right up to the ballast.
- **The train and its track.** Crushed stone, sleepers with their clips, masts with number plates; bogies, doors set
  into the sides, glass one can look in through and that mirrors the land.
- **Water.** Pebbles on the bottom, colour by depth, moving light on the bed, a dark wet edge. The train, the
  viaduct, the banks and the woods are mirrored even when they are out of the picture themselves.
- **People.** Heads with hair and hats, coats, skirts, rucksacks, a walk with its feet on the ground.
- **Towns.** Squares and streets laid with stones, worn and stained, moss in the joints.
- **Light.** Walls are lit by the glowing glass they face, sunlit gravel lights the stones on it, shade has a shape.
- **Green.** Real blades out to 130 m instead of 75, in tussocks, with clover, straw and seed; leaves in the
  colours of leaves.
- **Photo mode.** 10 to 800 mm lenses, tilt, any moment, up to 64 exposures. Each picture gets a postcard, a small
  file that goes back to it: `--postcard FILE.toml`.
- It is all made by the same rules in all six habitats. Nothing is placed for a camera.

**Found by moving, not in any still:** a willow's shade on the crag went almost black as one walked by; meadow and
clover met in a line that slid along; dark blue specks flickered in the grass; a change of wind made the grass and
the birds jump; people walked backwards on legs that ran too fast. All of these are gone.

There is something small to find beside the railway, for whoever lingers.

## Levels of detail

`--quality lighter`, `standard` or `high`, or the Detail box in the instruments (F1) and in photo mode.
Lighter keeps the look at under half the pixels, for a laptop. High adds grass, finer shadows and pebbles.

## Measured

On the laptop: RTX A1000 Laptop GPU (4 GB, 35 W), Vulkan (driver 620.85.2.0), 1920x1080, 4x multisampling, no
vsync, release build, after an hour's warmth. Old and new were run in turn, twice each; another low-priority job
was using the processor. The graphics card is what limits it.

| Average (ms), standard | Before | Now |
| --- | --- | --- |
| 1, shore | 62.8, 64.0 | 33.0, 33.2 |
| 2, reveal | 35.3, 35.5 | 28.7, 28.6 |
| 3, other shore | 34.8, 35.0 | 30.9, 30.9 |
| 4, crossing | 31.7, 31.8 | 28.0, 27.9 |
| 5, blue hour | 24.7, 24.8 | 19.3, 19.3 |
| 6, river cut | 57.9, 58.6 | 44.3, 44.1 |
| 7, far bank | 51.1, 51.5 | 44.8, 45.0 |

| `--route up_close` | Median | 95% under | Worst frame | Graphics memory |
| --- | --- | --- | --- | --- |
| lighter | 21.1 ms | 24.1 ms | 33 ms | 738 MB |
| standard | 40.7 ms | 44.5 ms | 67 ms | 889 MB |
| high | 49.1 ms | 53.0 ms | 69 ms | 1335 MB |

On this laptop `--quality lighter` is the one to walk about with, and standard the one for pictures.

## Hardware ray tracing

The simulator does not use it. SDL_GPU 3.4.22 cannot: it drops the features it needs without a word, and has no
way to bind an acceleration structure. `experiments/hardware_rays` is a separate program that traces the lake's
reflections in the same world, checked against the rasteriser and the processor. On the laptop one ray to a pixel
took 4.5 ms where the search through the picture took 2.8 ms, and is speckled; four rays are smooth and took
17.7 ms. It would put the houses, masts and wires in the water that the simulator leaves out. `FINDINGS.md` has
the rest.

## Known problems

- Tree crowns are still clumps of leaves on cards, most of all poplars, and from right underneath.
- Houses, masts and wires are missing from the water when they are out of the picture themselves.
- At night the train's windows throw no light on the ballast. In every habitat its board says "1 RING LINE".
- People share one face. There are no children. You yourself do not get shorter when you crouch.
- Thin reeds and far leaves still shimmer a little.
- In a wind, flocks of birds still come and go suddenly at the ends of the short habitats.
- Older builds do not open postcards from this one.
- Not tried: a Mac, any desktop, the high level on a fast card, and moving shadows with the clock running fast.
- The `tidy` check fails here: clang-tidy 23 has new rules that older code does not follow either.

## Next most useful experiment

Tree crowns with depth: boughs one can see into, and shade between them. They fill more of the picture than
anything else that still gives it away.

## Checking it

`--route up_close` repeats the measurement: some 20 seconds after loading, in any habitat. `--view river_cut --capture OUT.png`
takes the picture. `ctest --preset clang-release` runs the tests; `asan` and `ci-gcc` pass too.
