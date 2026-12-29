# Terragen: technical design

For whoever works on the code. [SPEC.md](SPEC.md) says what the plugin must do. This file says how.

## Modules

| Module | Type | Holds |
|---|---|---|
| `TerragenRuntime` | Runtime | Grid maths, noise, planet asset, planet actor, tile streaming, terrain and water components, vegetation, walking map, queries, Blueprint library |
| `TerragenGenerator` | Editor | Generation stages. No UI code. Takes plain inputs, returns plain data |
| `TerragenEditor` | Editor | Biome folder scanner, surface texture baking, Generate workflow, builder panel, menus, report, commandlets |

The test project `TerragenDev` holds the test character, test NPCs, test pathfinder and automation tests. None of it is in the plugin.

## Grid

- Six cube faces, equal-angle mapping: `dir = normalize(N + U*tan(u*pi/4) + V*tan(v*pi/4))`, `u, v` in [-1, 1].
- Level `L` has `2^L` tiles per face side, 64 cells per tile side. Leaf level is the smallest `L` whose widest cell, `R*(pi/2)/(64*2^L)`, is under 1 m.
- Radius is limited to 50–2600 m for now, because the whole planet is held in memory. The next level of tiles, needed from about 2,607 m on, has four times as many cells: 4 GB of planet data, and about 40 GB of memory to generate it.
- `FTerragenCellId`: 64 bits holding face, level, x, y.
- Neighbour lookup across faces uses a table worked out from the face axes. The cells at the cube's eight corners have seven neighbours.
- Generation works on **cells** (each belongs to one face). Tiles need **vertices**: a vertex height is the average of the four cells around it (three at a cube corner), worked out once per unique vertex and copied to every face that shares it, so seams match exactly.

## Generation stages (on cells unless noted)

1. **Shape.** Own seeded 3D gradient noise: continents, ridged mountains, hills, domain warp.
2. **Erosion and drainage, coarse to fine** (N/4, N/2, N). Each step: priority-flood depression handling, steepest-descent receivers with a little random jitter, implicit stream-power erosion in stack order, then slope limiting. Most steps run on the coarse grids, so the total stays in seconds.
3. **Scale** heights to the requested relief, then pick sea level by area-weighted percentile.
4. **Lakes.** Terragen scoops a basin for each lake into gentle ground a little above the sea. It looks for the largest lake first and accepts smaller and steeper places as the search goes on. Reshaped areas never overlap, and if fewer than half the lakes fit, the report says so. With no sea at all, the lowest basin becomes a lake so rivers have an end.
5. **Rivers.** Flow accumulation in m². Rivers start above an area threshold and are traced as polylines, main stems first, tributaries ending at confluences, then smoothed. Water height along a river is a running minimum downstream, never below its outlet.
6. **Detail noise** on vertices, faded out near water, then river beds and banks are carved by distance to the polyline. Banks are raised slightly above the water where needed so it is always contained.
7. **Water height field.** One value per vertex, or none. Sea, lakes and rivers all use it, extended a cell or two under the banks so the visible shoreline is where water meets land.
8. **Climate**, normalised 0–1: temperature from latitude and altitude, moisture from distance to water and noise.
9. **Biomes.** Each land cell scores every biome (climate fit blended with patch noise). Offsets are adjusted until area shares match. Small patches merge into neighbours. Blend weights come from repeated neighbour averaging of the one-hot map.
10. **Surfaces.** Ground, cliff and shore weights per biome from slope and nearness to water. Each tile keeps its eight strongest surfaces.
11. **Vegetation.** Candidates per cell from density and masks, shuffled, accepted with a spatial-hash spacing check. Trees first, then rocks, then bushes.
12. **Walking map**, region flood fill, validation, save.

Everything is seeded and independent of thread order.

## Planet asset

`UTerragenPlanetAsset` holds the settings used, a content hash, the biome and plant tables, the two baked texture arrays, and one `FTerragenPlanetData`:

| Data | Stored as |
|---|---|
| Ground and water heights | 16 bits per vertex over the planet's height range |
| Biome and river flow | A byte each per cell |
| Walking map | Flags, cost and region per cell, in one chunk per leaf tile |
| Surface weights | Compressed, for every tile of every level |
| Trees, bushes, rocks | 8 bytes each, sorted by leaf tile. An item's place in the list is its permanent ID |
| Rivers and lakes | Polylines with widths and water heights |

- **All of it stays in memory**: about 17 MB at 250 m and 1 GB at 2,600 m. It has no engine objects in it and never changes after loading, so any thread may read it without locks. Growth goes with the square of the radius, which is why the radius is limited to 2,600 m for now. Going further means loading this in pieces.
- Walking map versions are immutable snapshots. A change copies only the affected chunks and swaps in a new map, so a running search never sees half a change.

## Display

`FTerragenPlanetState` runs a planet: it decides what should exist, starts jobs, and adds finished results within a time budget per frame (`Terragen.FrameBudget`).

- `UTerragenTileComponent`: own primitive component and scene proxy. Every tile has the same shape, so all tiles share one 16-bit index buffer, and a tile's vertex buffers hold only 65 × 65 vertices plus skirts. `UDynamicMeshComponent` stores three separate vertices per triangle and would use roughly five times the memory.
- Quadtree detail is chosen from the camera, with horizon culling, since a small planet hides most of itself.
- Land never changes in front of the player because something else is late. Tiles load 8 m before they come over the horizon, every coarser tile above a shown one stays in memory to stand in for it, and a tile that has only just come over the horizon may be missing for a moment. A tile splits at one distance and joins again at a 10% larger one. `Terragen.World.Horizon` tests this.
- Tiles near a view or a streaming source are checked every frame, all others take turns over eight frames. So the largest planet, with 32,766 tiles, costs hardly more per frame than a small one.
- `-TourFilm=480` with `Tools/flicker.py` looks for anything that is drawn wrong for a single frame: it films a walk, then the same views at rest, and compares them.
- Collision: triangle meshes on leaf tiles near streaming sources, built on worker threads. `IsReady` is true only when they exist.
- Water: a mesh per tile from the water heights, drawn with Single Layer Water shading.
- Lumen knows the ground and water only from what is on screen, because tiles have no distance field or surface cards. The pictures look right all the same.

## Terrain material

- All surfaces of a planet are baked into two **texture arrays** at one size (default 1024): colour + height, and normal + roughness + AO. Any source texture size or format works. Video memory is fixed at 2.7 MB per surface.
- Each tile passes its surface indices as custom primitive data. Weights travel in vertex colour and two UV channels.
- One Custom HLSL node (`Tools/Shaders/TerragenGround.hlsl`) samples only surfaces whose weight matters. Ground is mapped by cube-face angles, blended near cube edges. Cliffs are mapped by height and contour.
- User materials without usable textures are baked to textures in the editor. That needs a graphics card.

## Vegetation

- Trees, bushes and rocks: one instanced component per mesh per leaf tile, with detail chosen per plant on the graphics card. Collision only near streaming sources.
- Ground cover: worked out near the camera from the seed on worker threads, in patches of 16 × 16 cells with at most four kinds of plant per biome. Never saved.
- **Nanite is off for vegetation**, whatever the mesh says (`Terragen.Nanite 1` turns it on). On a GTX 1650, a forest of Megascans trees took 38 ms per frame with it and 12 ms without.
- Plants beyond `WindDistance` stop swaying. Meshes whose far detail levels turn to face the camera are left out, because that uses the same mechanism (`FTerragenPlantType::bFacesCamera`).
- The built-in plants are lit as part of their whole crown: the normals on both sides of a leaf point outward. Lumen leaves a surface black if its normal points away from the viewer, so the material turns those just far enough, and lets the light on the other side shine through (two-sided foliage shading).
- When a planet is generated, scattered materials get "Used with Instanced Static Meshes" turned on. The editor does that by itself while you work, but a packaged game shows plain grey instead.

## Light on a sphere

Unreal's sky assumes everyone stands at the top of the planet. Three things put that right:

- The sun that Terragen adds uses per-pixel atmosphere transmittance, so its light depends on where each point is.
- `ATerragenSkyLight` follows the viewer. It also raises the number of places Unreal samples the air, because its defaults assume an Earth-sized sky.
- The water material stops scattering sunlight on the night side. Unreal's water ignores per-pixel transmittance, so without this, the sea glows at night beyond the shadow distance.

## Biome folders

- Every folder directly under the biome root (default `/Game/Terragen/Biomes`) is a biome, named after the folder.
- Optional subfolders sort assets explicitly: `Ground`, `Cliff`, `Shore`, `Trees`, `Bushes`, `GroundCover`, `Rocks`. Anything else is sorted by name, then by size and shape.
- The scan writes a `UTerragenBiome` asset in the folder. Later scans add new assets and drop missing ones, but never overwrite existing values.
- Climate and density are guessed from the folder's name and the meshes. A mesh's heavy first detail levels are skipped.
- Missing parts fall back to built-in assets, so an empty folder, or no folders at all, still gives a complete planet.
- Extra folders can be linked, for packs that must keep their original paths.
- Files that are missing, damaged or saved by a newer engine are named in the report and never replaced. A material that needs one is not saved either, because Unreal would drop the link for good.

## Built-in content

Made by scripts in this repository, so it can be rebuilt and has no outside licence. `Tools/build_content.sh` runs all of it: textures and meshes come from Python with numpy, then the `TerragenDev` commandlet imports them and builds the materials (`Source/TerragenDev/Private/TerragenContent.cpp`). Colours follow the art bible's palette. **Saved with UE 5.7**, because 5.8 can open 5.7 assets but not the reverse.

## Tests

All are Unreal automation tests in the test project. Names start with `Terragen.` Run them with `Tools/test.sh`.

They run without a window, and in that mode Unreal sends crash reports to Epic without asking. `Config/DefaultEditorSettings.ini` turns that off for this project, and usage data as well.

| Test | Checks |
|---|---|
| `Grid` | Cell maths and neighbours across all cube edges and corners |
| `Generate`, `Seeds` | Rivers fall and end in water, seams match, biome shares are met, nothing stands in deep water. `Seeds` repeats it on 20 seeds with two and four biomes; add `-SeedRadius=250` for full size |
| `World` | Solid ground matches the sampled ground, streaming, clearing and restoring plants, saving and loading what was cleared, and that walking never swaps the land in view for coarse land |
| `Paths` | Paths exist wherever region numbers say so |
| `Folders` | Sorting assets into biomes, rescanning, keeping hand-made changes, presets, leaving unreadable files alone, and the warning about heavy project settings |
| `Start` | A new planet gets a Player Start on dry ground, also after the land changes. Undo, redo, saving and opening a level. Nothing unloads with distance in an Open World level |
| `Materials`, `Panel` | Baking materials to textures, and making a planet with only the panel's buttons, then pressing Play and holding W to walk with a camera that stays behind the player, above ground, and turns evenly, and feet that do not slide, then Caps Lock to run. Both need a graphics card. `-PanelAssets=/Game/Oaks+/Game/Rocks` uses asset packs of your own, `-PanelOpenWorld` an Open World level |

Two more run as a game: `-TerragenTour=<folder>` photographs and times telling places, and the trials in `TerragenTrials.h` walk characters round the planet and run crowds. Both work in packaged builds.

## Opening the test project on a planet

The test project opens in an empty level, because planets are not kept in this repository. To have it open in a level of yours, name that level in `Config/UserEngine.ini`. Unreal reads this file last, and git ignores it:

```ini
[/Script/EngineSettings.GameMapsSettings]
EditorStartupMap=/Game/Test/MyPlanet
GameDefaultMap=/Game/Test/MyPlanet
```

`GameDefaultMap` is the level that a packaged game starts in.

## Working on two engine versions

- 5.8 builds in this folder. 5.7 builds in a copy, `Saved/UE_5.7`, because both engines would otherwise fight over `Binaries` and `Intermediate`. `Tools/test.sh` makes the copy and runs the tests in it.
- New content is created in the 5.7 copy, then copied back here before the next `Tools/test.sh`, which overwrites the copy.
