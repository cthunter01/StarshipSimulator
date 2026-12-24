# After Rain: progress note

The brief is `Cylinder-After-Rain.md`. This note is kept short and current.

## Launch

```sh
cmake --preset clang-release && cmake --build --preset clang-release
./build/clang-release/bin/StarshipSimulator
```

It opens standing beside the gravel path. **J** crosses to the other shore (about 85 s; any movement
key takes over). **1** shore, **2** reveal, **3** other shore, **4** crossing, **5** blue hour.
**F1** shows the instruments, **F** walks or flies.

The original: `--scenario data/presets/island_three.toml`, or Tab, then the gallery.

## What works

- A drawn valley: the Hourglass lake at your feet, the Fork directly overhead, hills, high rims.
- One continuous crossing with no cut and no flip at the axis. Flying across by hand keeps its view too.
- Glass ends that scatter light: the sky by day, gold at sunset, a blue hour, then stars.
- Water that reflects the far bank and the land overhead, with glitter worked out from the waves.
- Pebbled shores and a gravel path with puddles.

## In progress

Trees, ground cover, the railway, the town, shadows and clouds are being rebuilt on their own
branches (`wt/*`) and are not merged yet. The ones you see now are the old ones.

## Known problems

- Clouds are streaked and can hide the lake you are looking back at.
- The old pylons have invalid normals: they draw black, and leave bright dots in the water.
- Frame times have not been measured yet.

## Next most useful experiment

Merge the clouds, then keep the line between the two lakes clear of them.
