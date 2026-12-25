# After Rain: progress note

The brief is `Cylinder-After-Rain.md`. This note is kept short and current.

## Launch

```sh
cmake --preset clang-release && cmake --build --preset clang-release
./build/clang-release/bin/StarshipSimulator
```

It opens standing beside a gravel path, with a train about to cross the viaduct.

| Key | |
| --- | --- |
| **J** | cross to the other shore (about 85 s, no cut); any movement key takes over |
| **1** to **5** | shore, reveal (look up), other shore (look back), high crossing, blue hour |
| **T** | a seat on the train, and off again |
| **F** | walk or fly; **W** flies where you look |
| **F1** | the instruments |

**Best view:** 1, wait for the train, then 2. **Best minute:** 1, then J.

On a slower machine: `--lighter`, or the box in the instruments.

**The original:** the program as it was before this work, Island Three included, is commit `00e7579`.

## Island Three

`./build/clang-release/bin/StarshipSimulator --scenario data/presets/island_three.toml`, or Tab, then
the gallery. The same keys work there, and **6** is the promenade along the glass.

- The Hourglass, its hill town and its viaduct lie in one valley, the Fork in the next one round,
  seven kilometres away. **J** crosses between them, over the glass.
- Mountains along both sides of every valley, villages in the hill town's style, and a railway in a
  ring down each valley in place of the straight trams.
- The windows are a blue sky by day and clear at night. Panes clear round you when you come near, so
  you can still look out at the mirrors, the stars and the partner cylinder.
- Whatever a habitat file draws by hand (lakes, hills, trees, towns, railways, clouds, bookmarks)
  takes a `band`, the valley it lies in.

## The four small habitats

Same keys, same five views. Tab, then the gallery, or `--scenario data/presets/NAME.toml`.

| NAME | Season | At your feet | Across from it |
| --- | --- | --- | --- |
| `kalpana_one` | early summer | the Crescent, a viaduct, a town on its hill | the Ring |
| `island_one` | autumn | the Swan | the Three Islets |
| `stanford_torus` | spring | the Long Water, under a curving viaduct | the Stepping Stones, a sixth of the way round the ring |
| `coriolis_playground` | summer | the Hook: the path of a thrown ball as seen here | the Eye, and in the third valley the Drop |

- In the sphere and the torus the floor curves up at the sides. Water, streets and rails lie level on it.
- **J** in the torus flies along inside the tube, beside the spokes: a wheel has no open middle to fly across.
- The plain worlds these replace are kept in `tests/worlds`, and still generate exactly as they did.

## What works

- Two lakes with shapes you can recognise from four kilometres: the Hourglass at your feet, the Fork
  overhead. You can fly from one to the other, land, and look back.
- A hill town on terraces, with a square and a church; a railway with stations and a viaduct.
- One sun, shining in through the glass at one end. It lights the land, the clouds and their
  shadows together; the glowing glass fills the shade as a sky would.
- Clouds with depth that drift, cast shadows and open over the far bank; a shower passing by.
- Trees with real leaves near by and a canopy to the far side; grass, reeds, pebbles, puddles.
- Water that reflects the far bank and the land overhead.
- An eye that adapts, by day, to what it looks at.

## Measured

RTX 3090 Ti, Vulkan (driver 615.78.8.0), 1920x1080, 4x multisampling, no vsync, release build.

| | Views: average | 99% under | Crossing: average | 99% under | worst frame |
| --- | --- | --- | --- | --- | --- |
| After Rain | 6.4 ms | 11.1 ms | 7.3 ms | 14.3 ms | 18 ms |
| Island Three | 5.9 ms | 10.6 ms | 6.5 ms | 11.5 ms | 14 ms |
| Kalpana One | 5.2 ms | 10.6 ms | 6.2 ms | 11.4 ms | 29 ms |
| Island One | 6.3 ms | 12.1 ms | 7.4 ms | 11.8 ms | 26 ms |
| Stanford Torus | 3.6 ms | 7.6 ms | 5.3 ms | 7.7 ms | 19 ms |
| Coriolis Playground | 4.6 ms | 9.4 ms | 5.7 ms | 11.6 ms | 18 ms |

`--benchmark` times the views, `--benchmark --journey 0` the crossing. The first shore is the slowest view
in each (10.9 ms on average in Island One). With `--lighter`, After Rain's views averaged 3.9 ms on an
earlier build. The small habitats take 1 to 3 s to generate and 51 to 92 MB of graphics memory, After Rain
3 s and 209 MB, Island Three 9 s and 829 MB. No other machine has been tried.

## Known problems

- Leaves seen from right underneath look like cards, and a few thin boughs are too straight.
- People are simple block figures, plain next to the town.
- Some grass grows through the back edge of station platforms.
- Birds are dark specks from a distance.
- At the blue hour the near grass is very dark.
- The train's inside is plain.
- The torus's side walls are a painted pattern of terraces and greenery, not planted ones.

## Next most useful experiment

People: better figures in the square and on the path would do most for the sense of scale.

## Checking it

`--keys "T@2,W@5-9,QUIT@12"` presses keys by itself; `--capture FILE.png --view shore` takes a
picture; `ctest --preset clang-release` runs the tests.
