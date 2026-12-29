# StarshipSimulator

Walk around inside space habitats (O'Neill cylinders, Bishop rings, starships), look out the windows or up at
the land overhead, and see an astronomically accurate sky. The goal: help people picture a positive future in
space that we could actually build, with the real physics of spin gravity (Coriolis drift, gravity that fades
toward the axis) and real stars and planets outside.

<p align="center"><a href="docs/screenshots/kalpana_one/red-train-past-the-reeds.jpg"><img src="docs/screenshots/kalpana_one/red-train-past-the-reeds.jpg" width="100%" alt="Seeding reeds and bulrushes fill the foreground beside a stony stream bed. Behind them a red and cream two-car train runs along the top of a low bank, grassy at the left and faced with rock at the right. Its track curves away over a stone viaduct across a green lake, and beyond it a village with orange roofs and a pointed church steeple climbs steeply up the inside of the habitat, next to a large round window with white ribs."></a><br><sub>Kalpana One, early in the morning, from the reeds beside the stream. Past the train the ground keeps on rising, town and lake and all, until it meets itself overhead.</sub></p>

<p align="center">
<a href="#after-rain">After Rain</a> ·
<a href="#island-three">Island Three</a> ·
<a href="#kalpana-one">Kalpana One</a> ·
<a href="#island-one">Island One</a> ·
<a href="#stanford-torus">Stanford Torus</a> ·
<a href="#coriolis-playground">Coriolis Playground</a> ·
<a href="#out-of-the-windows">Out of the windows</a><br>
<a href="#what-is-in-it">What is in it</a> ·
<a href="#requirements">Requirements</a> ·
<a href="#build-and-run">Build and run</a>
</p>

## The habitats in pictures

Six habitats come with the program, and these are pictures from all of them. Each was taken in its photo mode
and is just as it came out, only made smaller. The hour, the weather and the moment are chosen, and the
evening and night views are exposed up to about a stop brighter than the program shows by itself.

You can go to where any of them was taken. Beside each picture is its postcard, with the same name and `.toml`
at the end, and this goes to the place and the moment, in photo mode (F2 steps out into it):
```sh
StarshipSimulator --postcard docs/screenshots/kalpana_one/red-train-past-the-reeds.toml
```

### After Rain

A valley with no far side: 4 km across and 4.8 km long, its fields running all the way round. The program
opens on this one.

<p align="center"><a href="docs/screenshots/after_rain/rainbow-beyond-the-puddled-path.jpg"><img src="docs/screenshots/after_rain/rainbow-beyond-the-puddled-path.jpg" width="100%" alt="View from knee height along a muddy path with wide, pebble-strewn puddles. Sunlit long grass rises on the right and dark reeds stand on the left. Rain streaks cross the picture. A rainbow drops from a grey cloud to a white hillside town with a church tower, behind a dark stone viaduct. On the right, fields and forest climb steeply out of the top of the frame. Thin curved lines of the window frame cross the pale sky."></a><br><sub>The last of the shower, a rainbow over the hill town, and puddles on the lake path.</sub></p>

<table>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/after_rain/lake-above-the-steeple.jpg"><img src="docs/screenshots/after_rain/lake-above-the-steeple.jpg" width="100%" alt="Looking steeply up at a white church tower with a clock showing nine and a grey spire. White clouds drift around it. Behind and above are green fields, woods, a river, a two-part blue lake and clusters of tiny houses, seen from above as if from an aircraft. Behind the belfry is part of a huge round window of blue sky."></a><br><sub>Nine in the morning by the church clock, and another lake with its villages where the sky should be.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/after_rain/ring-line-train-in-the-meadow.jpg"><img src="docs/screenshots/after_rain/ring-line-train-in-the-meadow.jpg" width="100%" alt="A red and cream train numbered 501, with '1 RING LINE' on its display and headlights on, curves towards the camera on a single track. The left half is a bank of long gold-green grass with a few white daisies and pink flowers. Behind are young trees, a cutting of pale rock, a blue-grey lake, and a village, river, woods and fields seen from above on rising land."></a><br><sub>The Ring Line comes round the bend, with a village tilted up beyond the lake.</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/after_rain/lamplit-village-by-the-lake.jpg"><img src="docs/screenshots/after_rain/lamplit-village-by-the-lake.jpg" width="100%" alt="Blue-hour view over the roofs of an alpine-looking village. Many windows glow yellow, and street lamps line two roads leading to a white church with a pointed spire beside a pale, shining lake. Dark land rises on both sides to a rounded opening of blue sky with pink and grey clouds."></a><br><sub>Lamps and windows come on as the last light turns the clouds pink.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/after_rain/night-train-and-milky-way.jpg"><img src="docs/screenshots/after_rain/night-train-and-milky-way.jpg" width="100%" alt="Night view across a rippled lake. A red and cream train with lit windows crosses a stone viaduct at the right. Behind it a hill town glitters with lit windows, its lamps reflected in the water. A huge round window with thin ribs fills the upper left with deep blue sky, stars, the Milky Way and a few pink clouds; dark fields curve up at the right."></a><br><sub>An evening train on the viaduct, with the Milky Way in the round window at the valley's end.</sub></td>
</tr>
</table>

### Island Three

Gerard O'Neill's giant: 8 km across and 32 km long, three valleys between three windows, turning once every
two minutes.

<p align="center"><a href="docs/screenshots/island_three/lake-in-the-sky.jpg"><img src="docs/screenshots/island_three/lake-in-the-sky.jpg" width="100%" alt="Seen from just above the water: green, white and red rowing boats at a wooden jetty beside a brown boathouse, a green meadow with lamps and benches, and a hill town under wooded crags. Above a band of blue sky and a bank of white cloud, the ground of another valley fills the top of the picture, with fields, a winding river and a dark blue lake holding a Y-shaped island."></a><br><sub>Boats wait at the landing while the next valley, lake and all, hangs above the clouds.</sub></p>

<table>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/island_three/hill-town-above-the-hourglass.jpg"><img src="docs/screenshots/island_three/hill-town-above-the-hourglass.jpg" width="100%" alt="High view over a town of about a hundred white houses with red and brown roofs and a church with a pointed spire. Behind it lies a dark blue lake in two parts, joined at a narrows under a curved viaduct, a small train near the shore, and patchwork fields and woods climbing to a long rocky ridge. A second village stands by a river, and white cloud arches over the far end of the valley."></a><br><sub>The hill town above the Hourglass, one lake in two halves, and the valley running on into the haze.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/island_three/train-over-the-narrows.jpg"><img src="docs/screenshots/island_three/train-over-the-narrows.jpg" width="100%" alt="A red and cream train of several cars on a curved stone viaduct with tall arches standing in a green lake. In front are long green and straw-coloured grass, small flowers, stones and clear rippled shallows. Behind are a hill town with a church tower, a sunny meadow, dark conifer woods and rocky peaks, with bright cloud at the top right."></a><br><sub>Over the narrows, from the long grass at the water's edge.</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/island_three/boats-at-sunset.jpg"><img src="docs/screenshots/island_three/boats-at-sunset.jpg" width="100%" alt="Evening on a lake shore: a red and a blue wooden rowing boat drawn up on stone paving with oars laid inside, and a plank jetty with more boats leading out into pink and silver ripples. Reeds, pebbles and part of a wooden boathouse are at the right. Across the water is a low island with tall narrow trees, dark mountains rise on both sides, and an arch of grey-pink cloud glows where the light comes through."></a><br><sub>Oars aboard for the night, as the last light comes down the valley.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/island_three/river-village-at-dusk.jpg"><img src="docs/screenshots/island_three/river-village-at-dusk.jpg" width="100%" alt="A riverside village at dusk under a deep blue sky. A church with an onion-topped tower and lit clock faces, and tall houses with yellow windows and red shutters, stand along the bank, their lights drawn out as wavering gold lines in the rippled water. A dark jagged ridge rises behind, and a great slanting bank of pink cloud fills the upper left."></a><br><sub>Lamplight on the river, and the last pink on the clouds.</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/island_three/pink-clouds-round-the-axis.jpg"><img src="docs/screenshots/island_three/pink-clouds-round-the-axis.jpg" width="100%" alt="Looking down the length of the cylinder from the axis. Pink and lilac clouds make a ring round a dark blue circle at the centre. Three bright blue windows and three dark valleys alternate round it like the slices of a cake; one valley, at the upper right, holds a lake with a three-armed island."></a><br><sub>From high in the middle, looking along the axis at sunset: three valleys, three windows and a tunnel of cloud.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/island_three/sister-world-over-river-village.jpg"><img src="docs/screenshots/island_three/sister-world-over-river-village.jpg" width="100%" alt="A village at night beside water: lit windows, street lamps and a church with glowing clock faces, reflected as wavering gold lines. Above a dark jagged ridge the sky is deep blue with stars, the bright dusty band of the Milky Way and a small half-lit Earth. A long cylinder with a white domed end, specks of town lights along its side and a pale rectangular mirror stands at the right."></a><br><sub>The same village, on an October night. Through the window: the Earth, the Milky Way and the partner cylinder, 80 km off.</sub></td>
</tr>
</table>

### Kalpana One

500 m across and 325 m long, so everything is close: the whole loop of land is 1.6 km round, with a lake over
your head.

<p align="center"><a href="docs/screenshots/kalpana_one/clear-water-under-the-viaduct.jpg"><img src="docs/screenshots/kalpana_one/clear-water-under-the-viaduct.jpg" width="100%" alt="A low view across clear shallow water with rounded pebbles showing on the bed. A pale stone viaduct with a row of round arches runs away to the right, and its piers are mirrored in ripples. A red and cream train crosses it, a church steeple rises behind the parapet, bulrushes stand at the right, and the green land behind goes straight up with a railway and a stream climbing it."></a><br><sub>Kneel at the water's edge and you can count the pebbles while the train goes over.</sub></p>

<table>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/kalpana_one/market-below-the-ring-lake.jpg"><img src="docs/screenshots/kalpana_one/market-below-the-ring-lake.jpg" width="100%" alt="A paved village square in afternoon sun. Two wooden market stalls with striped awnings stand beside trees at the right, with a man in a checked shirt behind one and someone sitting on a bench. A man walks past yellow and white houses and a cafe terrace at the left, and there is a stone fountain in the middle. Behind the houses the ground rises like a wall, with a round green lake, its small island, a boathouse and another village seen almost from above."></a><br><sub>Market stalls in a village square, and the lake called the Ring above the last roofs.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/kalpana_one/rowing-boats-at-sunset.jpg"><img src="docs/screenshots/kalpana_one/rowing-boats-at-sunset.jpg" width="100%" alt="Evening on a lake with the sun low behind a long curved stone viaduct. The water shines pale pink and silver on the left and turns clear on the right, where the pebbles of the bed show. A blue and a green rowing boat are tied to a wooden jetty, among tall reeds touched with gold. The land climbs to the upper right with trees and a railway."></a><br><sub>Low sun on the lake called the Crescent.</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/kalpana_one/sunset-lake-above-the-steeple.jpg"><img src="docs/screenshots/kalpana_one/sunset-lake-above-the-steeple.jpg" width="100%" alt="A view steeply upward from a village at sunset. A pale church tower with stone corners, a clock and a slate spire stands in the centre. Directly above it, beyond cream and gold clouds, a band of green land crosses the sky with a dark crescent-shaped lake, a white viaduct across it, and two villages seen from above. Pale blue and pink round windows lie to the left and right of the land. Houses with a few lit windows stand at the right and trees at the left."></a><br><sub>Sunset, looking up past the church: a lake, a viaduct and two more villages.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/kalpana_one/milky-way-over-the-town.jpg"><img src="docs/screenshots/kalpana_one/milky-way-over-the-town.jpg" width="100%" alt="A small town at night along a rising curve of land, with lit windows, a tall church steeple with lit clock faces, and gold reflections in a dark lake. Behind it a very large round window with thin ribs shows a deep blue starry sky, with the bright band of the Milky Way beside the steeple and the Large Magellanic Cloud as a pink and blue patch at the left. An empty stone viaduct crosses the lower right corner."></a><br><sub>The Milky Way and the Large Magellanic Cloud through the great window at the end of the world.</sub></td>
</tr>
</table>

### Island One

A sphere 500 m across, O'Neill's first design for ten thousand people, in its autumn.

<p align="center"><a href="docs/screenshots/island_one/train-below-town-and-lake.jpg"><img src="docs/screenshots/island_one/train-below-town-and-lake.jpg" width="100%" alt="A red and cream two-car train comes towards the viewer up a grassy slope with gold birches on the left. Behind and above it, on ground that keeps rising to the top of the picture, are a small station, a town of white houses round a church spire, a terraced vineyard, a green lake and an empty stone viaduct."></a><br><sub>The evening train climbs out of the station; the town and its lake stand on the hillside above it.</sub></p>

<table>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/island_one/rowing-boats-and-golden-willow.jpg"><img src="docs/screenshots/island_one/rowing-boats-and-golden-willow.jpg" width="100%" alt="A blue and a red wooden rowing boat with oars lie on a pebble beach beside a plank jetty with more boats tied to it. Pebbles show through the clear green shallows. A golden willow stands on a small reedy island and is reflected in the lake. Beyond it a vineyard, a white church and a village tilt up the rising land on the right, and a boathouse stands at the right edge."></a><br><sub>Clear water, a pebble beach and a willow in full gold.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/island_one/oak-leaves-over-the-roofs.jpg"><img src="docs/screenshots/island_one/oak-leaves-over-the-roofs.jpg" width="100%" alt="Looking down through bright yellow oak branches on slate and red tile roofs. A church with a tall pointed spire stands at left. Below is a paved square with two striped market stalls, a fountain and a row of gold trees. Behind it a red and white train crosses a stone viaduct over a green lake, and wooded meadows rise beyond."></a><br><sub>Early morning over the market square, through the leaves of an oak.</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/island_one/evening-square-village-overhead.jpg"><img src="docs/screenshots/island_one/evening-square-village-overhead.jpg" width="100%" alt="A paved town square in low evening light with long tree shadows. Two people stand at a stone fountain, one with a basket, another walks across, and one sits on a bench by a low wall. Behind them are a church tower with a clock, market stalls, gold trees and a street of shuttered houses. On the steep green land above hang vineyard rows, forest and a second village with its own church."></a><br><sub>People meet at the fountain, and another village looks down from the hillside.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/island_one/earth-behind-the-church-spire.jpg"><img src="docs/screenshots/island_one/earth-behind-the-church-spire.jpg" width="100%" alt="Night in a village with lit windows and dim gold trees. A church tower with a glowing clock face rises into a huge round ribbed window that fills the upper left of the picture. Through the glass are the pink and blue clouds of the Milky Way, scattered stars and a small blue and white Earth just left of the spire."></a><br><sub>After dark: the Milky Way in the round window, and the Earth beside the spire.</sub></td>
</tr>
</table>

### Stanford Torus

A wheel 1.8 km across with a valley running round inside its rim, in its spring.

<p align="center"><a href="docs/screenshots/stanford_torus/ring-line-train-in-flowers.jpg"><img src="docs/screenshots/stanford_torus/ring-line-train-in-flowers.jpg" width="100%" alt="Seen from low in tall grass dotted with yellow, violet, pink and white flowers, a red and white train numbered 501, its board reading 1 Ring Line, comes up a grassy slope with its headlamps lit. Behind it are a small station, a curving stone viaduct, two clumps of poplars, a strip of lake and green land climbing out of the top of the picture."></a><br><sub>The train comes up out of the station past a slope of wild flowers.</sub></p>

<table>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/stanford_torus/lakeside-town-and-viaduct.jpg"><img src="docs/screenshots/stanford_torus/lakeside-town-and-viaduct.jpg" width="100%" alt="View from above the rooftops of a small lakeside town in low evening sun: orange roofs on the left, a tall church with a pointed spire beside a paved square with a fountain and lit lamps, a green lake with rocky banks, and a red and white train on a curved stone viaduct at the lower right. Behind the church a wood with pale pink blossom and a railway line climb steeply to the top of the frame between high, terraced-looking green walls."></a><br><sub>Beyond the church the valley floor just keeps climbing.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/stanford_torus/boats-over-clear-water.jpg"><img src="docs/screenshots/stanford_torus/boats-over-clear-water.jpg" width="100%" alt="Clear green lake water seen from the shore, with bright rippling lines of light over a pebbled bed. A blue and an orange rowing boat are tied to a wooden jetty and cast shadows on the bottom. A few reeds stand in the shallows, and the arches of a stone viaduct cross behind."></a><br><sub>Sunlight on the bed of the lake, under the boats.</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/stanford_torus/orchard-in-blossom.jpg"><img src="docs/screenshots/stanford_torus/orchard-in-blossom.jpg" width="100%" alt="Rows of small orchard trees, some in pale pink and cream blossom and some in green leaf, run away across mown grass and rough meadow in low evening light, each with a long shadow. A larger blossoming branch fills the left edge in the foreground."></a><br><sub>An orchard in blossom, in the last of the sun.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/stanford_torus/evening-street-with-earth.jpg"><img src="docs/screenshots/stanford_torus/evening-street-with-earth.jpg" width="100%" alt="A village street at late dusk with lit windows and street lamps, and a church with a glowing clock face. Ahead the dark land climbs steeply to two more clusters of village lights. Above it, through a ribbed glass ceiling, are the pink and violet Milky Way, stars, the small blue and white Earth, and one of the wheel's spokes, bright white in the sunlight outside, rising out of view."></a><br><sub>From the village street: a sunlit spoke of the wheel, the Earth and the Milky Way through the glass ceiling, and two more villages up the ring.</sub></td>
</tr>
</table>

### Coriolis Playground

250 m from floor to axis and turning almost twice a minute: throw a ball here and watch it curve.

<p align="center"><a href="docs/screenshots/coriolis_playground/jetty-and-viaduct.jpg"><img src="docs/screenshots/coriolis_playground/jetty-and-viaduct.jpg" width="100%" alt="A wooden jetty with rowing boats tied beside it leads into a green lake. Tall pale reeds and a few cattails grow at the left. Across the water a red and cream train crosses a curved stone viaduct with several arches, with trees, a footpath and low rocky hills behind, under a wide blue window crossed by curved ribs."></a><br><sub>Boats at the jetty, on a still morning.</sub></p>

<table>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/coriolis_playground/train-under-a-lake.jpg"><img src="docs/screenshots/coriolis_playground/train-under-a-lake.jpg" width="100%" alt="View from low in a meadow of grass, white daisies and small purple flowers. A two-car red and cream train stands out on a grassy embankment. Behind it is a long band of blue window crossed by thin ribs, and above that, seen as if from an aircraft, another green valley with a hook-shaped lake crossed by a curved viaduct, a round pond, woods and a village with a church spire."></a><br><sub>A train on the hillside above the flowers, and overhead the next valley with a railway of its own.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/coriolis_playground/cafe-under-another-valley.jpg"><img src="docs/screenshots/coriolis_playground/cafe-under-another-valley.jpg" width="100%" alt="Three houses on a paved square, seen from standing height. The middle one has an orange tiled roof with two dormer windows, a balcony full of red flowers, a green and white striped awning, and two cream parasols with small tables and chairs in front. Above the roofs is a strip of blue window, and above that another valley with a lake and island, two villages and a curved railway viaduct."></a><br><sub>Cafe tables in the sun, with two villages and a lake above the rooftops.</sub></td>
</tr>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/coriolis_playground/daisies-above-the-pond.jpg"><img src="docs/screenshots/coriolis_playground/daisies-above-the-pond.jpg" width="100%" alt="Long grass fills the lower half of the picture, with white daisies and a few pink flowers close to the viewer. Beyond it lies a small green pond with a jetty and boats at the left, a large willow and a winding path at the right, houses with orange roofs among trees, and dark hills under a blue window with curved ribs."></a><br><sub>Sit down in the long grass among the daisies.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/coriolis_playground/milky-way-over-the-town.jpg"><img src="docs/screenshots/coriolis_playground/milky-way-over-the-town.jpg" width="100%" alt="A hillside town at nightfall seen from the height of its roofs. Windows glow yellow in the houses and in the church, which has a tall dark spire and lit clock faces, and golden trees stand around a paved square with a fountain. Behind the town a huge window shows a deep blue sky with stars, the pink and white band of the Milky Way and a small blue Earth. Another dark valley with pink clouds and a few lit houses hangs overhead."></a><br><sub>Nightfall in autumn: the Milky Way and a small blue Earth behind the town.</sub></td>
</tr>
</table>

### Out of the windows

By day the glass scatters sunlight and is the sky. After sunset it clears, and the real stars are there, where
they should be for the date.

<table>
<tr>
<td width="50%" valign="top"><a href="docs/screenshots/kalpana_one/wildflowers-at-the-edge-of-space.jpg"><img src="docs/screenshots/kalpana_one/wildflowers-at-the-edge-of-space.jpg" width="100%" alt="Dark green grass with small wild flowers along the bottom of the picture. Directly behind it, through a window crossed by pale blue ribs, is black space full of stars, the brown and white band of the Milky Way, and the two Magellanic Clouds. At the right the glass still glows pale lilac after sunset."></a><br><sub>Kalpana One: grass and wild flowers right up to the glass, then nothing but stars.</sub></td>
<td width="50%" valign="top"><a href="docs/screenshots/after_rain/boats-under-the-round-window.jpg"><img src="docs/screenshots/after_rain/boats-under-the-round-window.jpg" width="100%" alt="Night view across a calm lake. Two wooden rowing boats, one blue, lie on the shore at left, and a plank jetty with more boats runs out at right. Dark fields and woods curve up both sides around an enormous round window of deep blue sky with stars, a faint band of the Milky Way and a few pink clouds, reflected in the water. A small train with lit windows crosses a stone viaduct in the distance."></a><br><sub>After Rain: rowing boats under the great round window, as the first stars come out.</sub></td>
</tr>
</table>

## What is in it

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
