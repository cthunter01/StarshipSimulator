# After Rain • An O’Neill cylinder in C++

You’re the lead graphics engineer and art director on my existing C++ O’Neill cylinder simulator. You have a generous session to do something spectacular. Open the repository, build the application, make the engineering decisions, implement the changes and test them. Start now and keep going through playable results. A proposal alone would leave the job unfinished.

## The moment I want to experience

I’m on a gravel path beside a lake just after a summer shower. The camera is at eye height. Close by, the light catches the wet edges of stones. Reeds lean in the breeze. Across the water a little electric train comes out of the trees and crosses a low viaduct in front of a hillside town. The last carriage slips into shadow as a gap in the clouds lights up the far bank.

For the first few seconds, I could be standing beside a lake in the Alps.

Then I look up.

The fields behind the town climb impossibly far. I follow the curve of the valley past a bank of cloud. Through a break in the haze, directly overhead, I can make out a second lake with a distinctive forked island. Sunlight glints off its surface. A whole other landscape hangs above me.

**I want to be able to fly there, land, and look back at the place I started.**

That reciprocal view is the heart of this project. Give the first lake a recognizable silhouette too. If there's already a better pair of landmarks in the generated world, use them. This should feel like a photograph of a place where people have lived for generations, with one extraordinary fact about its geography.

## First decision • How much of the existing project should survive?

I built this with AI assistance. I know the experience better than its internals. Expect to find some combination of generated terrain, lakes, rivers, forests, settlements, trains, people, birds, clouds and weather. Check what actually works. Preserve the things that give the world its character.

- Read the repository instructions and inspect the working tree before changing anything. Protect my local edits and keep the original version runnable. Use an isolated branch or a parallel build target as appropriate. Avoid destructive Git operations, system-wide changes, publishing and paid services.
- Find the build and run commands, graphics backend, shader pipeline, supported GPU features, world units, cylinder dimensions, coordinate conventions, camera controls, simulation update loop and asset sources. Trace a terrain patch and one moving object from generation to pixels. Look for hard limits on lighting, view distance, scale and geometry detail.
- Run a baseline if possible. Save a few reference frames and record the seed, view, settings and performance. If startup fails, diagnose the smallest useful fix. Keep this investigation short.
- Choose a route using concrete evidence from this repository. **Upgrade in place** if the renderer supports the passes and data we need. **Build a new renderer alongside the old one** if the world data is good but the drawing code is restrictive. **Start a separate C++ prototype** if even extracting a useful scene is impractical. In that case keep the old project intact, reuse its best algorithms or data where practical, and prove the prototype with actual curved terrain, a moving subject and a controllable camera early.
- If unsure, settle it with a small experiment. For example, draw one existing patch with a new material, a shadow and distance haze, then view it from the opposite wall. Pick the simplest route with a credible path to the target. Give me a short decision with file names and proceed without waiting for routine approval.

Stay native C++ on Linux. Use the existing build system and libraries when they work. You may change the graphics approach if it buys a visible improvement this session. Keep dependencies proportionate. Prefer existing assets and original procedural work. For any new external assets, verify reuse rights and record source, license and attribution. Keep the demo usable offline after setup.

## Get something beautiful on screen early

Work in playable increments. The ordering below is deliberate. Spend most of the session looking at and improving the actual scene. Keep a known-good way to launch it after each major change.

### 1 • Find the shot

Scout the world. Choose a repeatable seed and camera with foreground texture, a middle-distance subject, a long view across water and a clear route for the eye to follow the cylinder's curvature. Orient the main view across the circumference enough to see the land rise. A straight view along the axis tells a different story.

Add a small, repeatable way to revisit these views, using existing controls or a simple launch option where possible.

| Bookmark | What it should reveal |
| --- | --- |
| Shore | Standing height, wet ground, waterline, trees, town and a moving train |
| Reveal | Same feet, tilted up. Follow uninterrupted terrain into the far side through layers of air |
| Other shore | View from beside the second landmark, looking back at the first |
| High crossing | Off-axis aerial view of both inhabited surfaces, cloud depth and the cylinder’s scale |
| Blue hour | The first viewpoint after sunset, with warm windows and scattered lights climbing the wall |

Prioritize the first three. Use a natural field of view. Make the first launch land somewhere worth looking at. Put the interesting motion in reach within seconds, even if it requires choosing a specific starting time for the demo.

### 2 • Solve light, distance and scale

Use engineering judgment on the algorithms. Aim for a coherent result across a walk, a fast flight and a slow turn in place.

- Establish consistent units and a believable human scale. Check local vertical, surface normals, winding, camera roll and object placement around the circumference. Local up on the inhabited surface points toward the axis. Respect the project's existing rotating frame. Avoid unstable orientation near the axis.
- Keep the far wall visible. Check near and far clipping, depth precision, culling, terrain seams and jitter. Use camera-relative rendering, reversed depth or other measures where the observed problem warrants them. Make sure a distant mountain survives when its individual trees are culled.
- Establish one coherent light source motivated by the habitat design. Use the existing windows, mirrors or central lighting if present. Otherwise choose a plausible approximation and explain it briefly. Ensure the lighting can reach the interior. Give shadows direction, softening, contact and enough ambient fill to retain detail. Match lighting on the ground, clouds, water and distant terrain.
- Work in linear light with sensible exposure and a restrained display transform. Protect highlights on bright clouds and water. Let wood, stone and foliage keep their color in shadow. Avoid exaggerated bloom, saturation, sharpening and lens effects.
- Treat the air **inside the cylinder** as part of the scene. Start with stable distance-dependent extinction and light scattered toward the eye. Refine using the actual path through the habitat, with density informed by radial altitude if useful. A ray across the diameter can pass through denser air at both ends. Keep the far side faint, legible and richly varied. Avoid an opaque sky dome or a uniform fog cutoff that erases the reason we're here.
- Give the eye familiar scale references at several distances. A rail car, a roof, a line of trees, field boundaries, a river delta and a cloud shadow each tell me something different about how large this place is.

### 3 • Make one stretch of shoreline exceptional

Select the most visible weaknesses in the actual frames. Use these ideas as an art direction menu. Carry improvements into the rest of the world through reusable placement rules and materials.

- **Land.** Blend by slope, elevation, moisture and land use. Break up repeated textures at multiple scales. Add exposed rock on cuts, darker damp soil, gravel at the shore, footpaths and irregular vegetation margins. Keep small detail stable in motion.
- **Water.** Give the lake real depth cues, shallows, ripples that vary with wind, grazing reflections and broken highlights. Let it reflect the extraordinary landscape above it. Use an affordable fallback for reflected objects outside the camera frame. Check for floating banks, gaps and reflections that slide when the camera moves.
- **Vegetation.** Arrange trees in stands with clearings, young growth and underbrush. Vary silhouettes, density, color and age. Provide convincing nearby trunks and leaf clusters. Keep the distant canopy visually continuous. Use instancing and distance-appropriate detail.
- **Town.** Make it obvious why people built here. Follow contours and shorelines. Put a station near a square, paths between doors, retaining walls on slopes, gardens behind homes. Use a small, coherent family of building materials and rooflines. Give the town a recognizable landmark.
- **Movement.** Let the train pass behind trees and emerge into light. Keep wheels on rails and carriages following the curve. Add a few small signs of life where visible. A cyclist waiting at a crossing or birds lifting off the water can do more than thousands of distant agents.
- **Weather.** Start with drifting broken cloud and broad moving shadows. Coordinate the light with gaps in the cloud cover. Add volumetric depth, localized showers and wet surfaces if they improve the scene within budget. Let neighborhoods dry unevenly as the sun returns.

Use actual geometry and live simulation wherever the camera can travel. Preserve free exploration. A landscape painted into the sky will fail the trip to the opposite shore.

### 4 • Give me a reason to stay

Once the lake and overhead reveal work, pick the highest-impact additions you can finish and verify. My preferences, in order, are below.

1. **A guided journey.** One key starts a gentle, interruptible tour lasting about 60–90 seconds. Linger at the water, follow the train, tilt up slowly, accelerate smoothly across the interior and settle at the other lake looking home. Use a stable camera frame through the crossing. Let me take control at any point. Hide UI for clean views.
2. **Blue hour.** Advance time until the lights come on. Let the upper landscape catch the last light while the near village falls into shadow. Windows light up in clusters, a train threads through the dark, and water picks up distant lights. Preserve enough ambient light to read the cylinder.
3. **Ride the train.** Board a moving car, look freely through a side window, cross the viaduct, pass through a cutting and roll into the station. Let me get off and walk back to the shore.
4. **A weather front overhead.** Watch rain sweep across the opposite hillside while the near shore stays sunlit. Fly through the cloud and emerge above the rain.

If the foundations need more attention, spend the remaining effort there. I would happily trade the later features for a truly convincing first minute.

## Use your eyes throughout

Make repeatable captures inexpensive. If practical, support a seed, camera bookmark, simulation time, fixed viewport, warm-up frames, screenshot path and clean exit. Reuse any existing capture tools. Keep this small.

After the first playable result and each substantial visual change, run the app, capture the same views and **open the images yourself** if your tools allow it. Compare the frames at full size and as thumbnails. Identify the three strongest visual clues that this is computer-generated. Fix the most distracting one, capture again and judge whether the change actually helped. Do several passes. Include a view outside the carefully chosen demo area and a short sequence of frames in motion.

Questions to ask while looking at the result include the following.

- Can I tell how big the place is without reading a label? What catches my eye first?
- Does the near view look like somewhere I could walk? Are the buildings, tracks, trees and stones grounded?
- Can I trace the land continuously to the opposite side? Does the distant terrain have enough contrast to recognize the two landmarks?
- As I travel, do I see texture swimming, shadow shimmer, abrupt detail changes, clipping, holes, upside-down objects, camera flips or exposure pumping?
- Does the result still look good if I turn around?

If a display or GPU is unavailable, try an available offscreen path or software renderer for correctness. If rendering or image inspection remains unavailable, keep building and testing what you can. Leave me a single local command to launch or capture the views. Clearly separate what you saw, what you measured and what remains unverified.

## Use the session well

I have plenty of inference budget today and a limited evening. Spend it on experiments and refinement. If parallel agents are available and useful, give them independent jobs such as investigating renderer constraints, improving terrain placement or reviewing captures. Give each writer separate files and keep one integrator responsible for the build and final visual result.

Aim for smooth interaction at 1080p on the available hardware. Target 60 fps where practical and offer a lighter setting if needed. Measure frame times after warm-up, especially during a crossing. Report the renderer, hardware, resolution and settings with any performance numbers. Keep software-renderer measurements separate. Profile before making major optimizations.

Keep a short progress note with the launch command, current best view, what works, outstanding problems and the next most useful experiment. Update it at playable milestones so a fresh session can resume immediately if usage runs out. If time gets tight, stabilize the best build and leave the optional work for later.

## Finish by letting me play

Do one final build and smoke test. Try the normal launch, the showcase, a camera transition, manual exploration and clean exit. Check that there is still a route to the original experience. Leave representative before-and-after images locally when capture is available. Keep generated builds and large capture files out of source control.

Tell me the exact commands to build and launch, which keys to press, where to find the best images, what you chose to keep or replace and why, and any known limitations. Keep the report brief. Lead with how to see the best thing you made.

I want to start the program, get distracted watching the train, and then remember to look up.
