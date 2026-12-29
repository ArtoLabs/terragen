# Terragen: Specification and Development Plan

Status: approved 2026-12-28, first version built the same day. How to use it: [GUIDE.md](GUIDE.md). Technical design: [ARCHITECTURE.md](ARCHITECTURE.md).

Part 1 says what the plugin is. Part 2 says how to build it, in what order, and how we know each step works. Section 17 lists the choices made here that were not explicitly agreed in discussion.

---

# Part 1: Specification

## 1. Purpose

Terragen is a plugin for Unreal Engine 5.7 and 5.8 that generates a complete spherical planet from a group of settings. The developer picks settings, presses **Generate**, and gets a finished planet: shape, rivers, lakes, biomes, materials and vegetation. Nobody paints or sculpts anything.

Terragen is an engine for **your** assets. You put meshes, textures and materials in a folder named after a biome, and Terragen turns those folders into a planet. It also comes with basic textures, trees and rocks, so it makes a complete simple planet with no assets added at all.

A planet is generated once, during development, and saved. The shipped game loads the saved result. Players never wait for generation, and the land never changes shape.

The plugin is for one game, the World simulator. It will not be sold, and may later be released as open source.

### Fit with the rest of the game

- **Art bible:** a guide to colour and style only. It does not decide how the planet or plugin is built. Surfaces are matte and colours slightly muted.
- **WeatherGen and other plugins:** they adapt to Terragen, never the other way round. WeatherGen currently assumes one fixed "up" and will be updated later, as separate work, to use Terragen's up direction.
- **Starting state:** a new planet has land, water and vegetation only. No buildings, roads or people.
- Nothing bought or downloaded goes inside the plugin, and no Blueprints are required.

## 2. Scope

### In the plugin
- Generating and saving planets
- Displaying, streaming and colliding with terrain
- Rivers, lakes and seas
- Biomes, terrain materials and vegetation
- Answering questions about the land: height, slope, biome, water, walkability
- Removing and restoring vegetation when another plugin asks

### Not in the plugin
These belong to the game or to other plugins, which use the interface in section 11.

| Not here | What Terragen provides instead |
|---|---|
| NPCs, pathfinding, crowds, road networks | A baked walking map to search |
| Buildings, building placement rules, interiors | Site measurements and vegetation clearing |
| Economy, jobs, ownership, resource deposits | Biome, water and terrain queries |
| Character gravity and movement | The "up" direction at any point |
| Save games | A small vegetation state to include in the game's save |
| Weather, day/night, sky, spaceships | Planet centre, radius and sea level |

**Rule:** Terragen never depends on another game plugin. The others depend on it.

### Never planned
Digging, land deformation, caves and overhangs. The surface has exactly one height in each direction from the planet's centre. Overhang shapes can come from placed rock meshes.

## 3. Requirements

| # | Requirement |
|---|---|
| R1 | A player can walk in a straight line around the whole planet and return to the start. |
| R2 | A planet is made entirely from settings and a seed, with no manual work. |
| R3 | The same settings, seed, assets and plugin version give an identical planet on the same machine. |
| R4 | Any static mesh, tiling texture set or surface material can be used, from any source or made by hand. No asset library gets special treatment in code. |
| R5 | Rivers never flow uphill, and always end in a lake or the sea. |
| R6 | Other plugins can read the walking map quickly, from any thread. |
| R7 | Game code is told when an area is ready to stand on. Nothing falls through unfinished ground. |
| R8 | The first planet runs on a GTX 1650 with 4 GB of video memory. |
| R9 | Planet size is a setting. Growing it must not require changing the interface in section 11. |
| R10 | A level can hold several planets. |
| R11 | The whole planet is open to explore. No spot is special, and nothing assumes a fixed "up". |
| R12 | The same source builds and passes its tests on UE 5.7 and 5.8. |
| R13 | A folder of assets is enough to define a biome. Sorting and sensible settings are automatic, and every one can be changed by hand. |
| R14 | With no added assets, the built-in content still makes a complete planet. |

## 4. Settings

Stored in a `UTerragenPlanetPreset` data asset. Presets are saved copies of this asset.

| Setting | Meaning | Default |
|---|---|---|
| Seed | Whole number that selects the world | 1 |
| Radius | Planet radius | 250 m |
| Relief | Height from lowest to highest point | 30 m |
| Ruggedness | Smooth hills to sharp mountains, 0–1 | 0.5 |
| Water coverage | Share of surface under the sea, 0–0.9 | 0.3 |
| Rivers | How readily rivers form, 0–1 | 0.5 |
| Lakes | How many natural basins stay filled, 0–1 | 0.5 |
| Erosion | How worn the land looks, 0–1 | 0.5 |
| Biomes | Every biome folder, or a chosen list, each with a **share** | Every biome folder; built-in biomes if there are none |
| Surface texture size | Size every ground texture is stored at: 512, 1024 or 2048 | 1024 |
| Biome patch size | Typical width of one biome area | 150 m |
| Border blend | Width of transitions between biomes | 12 m |
| Climate influence | 0 = biomes go anywhere, 1 = strictly follow climate | 0.7 |
| Vegetation density | Multiplier over all biomes | 1.0 |
| Max walkable slope | Steepest ground marked walkable | 40° |
| Max wading depth | Deepest water marked walkable | 0.5 m |

**Shares are relative.** 2 and 1 means two thirds and one third, so shares cannot contradict one another. They apply to land, not sea floor. Results should land within 3 percentage points of the request. Where climate and shares conflict, shares win. If the target is missed, generation finishes and the report says by how much.

Settings outside their limits, or a biome list with nothing usable in it, stop generation with a message that says which.

## 5. The planet grid

Everything rests on this grid, so it is fixed first.

- The planet is a cube projected onto a sphere, with six faces.
- Each face uses equal-angle spacing. The largest cell has about 1.4 times the area of the smallest.
- Each face is a quadtree of **tiles**. Every tile has 64 × 64 cells and 65 × 65 height points.
- Tiles at the finest level are **leaf tiles**. Coarser tiles cover the same ground in less detail and are used at a distance.
- The number of levels is chosen from the radius, so cells stay under 1 m wide.

| Radius | Trip around at 6 m/s | Leaf tiles | Cells | Cell width | Height data, all levels |
|---|---|---|---|---|---|
| **250 m (first)** | 4.4 min | 384 | 1.57 million | 0.54–0.77 m | 4.3 MB |
| 564 m | 9.8 min | 1,536 | 6.29 million | 0.61–0.87 m | 17.3 MB |
| 2,600 m (largest now) | 45 min | 24,576 | 101 million | 0.70–1.00 m | 277 MB |
| 5 km (later) | 87 min | 98,304 | 403 million | 0.68–0.96 m | 1.1 GB |

**Cell ID.** `FTerragenCellId` is a 64-bit value holding face, level, X and Y. It stays the same for the life of a baked planet, so other plugins may save it.

**Neighbours.** Each cell has eight neighbours, except at the cube's eight corners, where a cell has seven. Neighbour lookup handles face edges, so callers never need to know that faces exist.

**Coordinates.** Unreal units (cm) in double precision. The planet actor may be moved or rotated when placed, but not scaled, and does not move during play. Day and night come from moving the sun.

## 6. Generation pipeline

Runs in the editor on worker threads, with progress and a Cancel button. Each stage reads the results of earlier stages and is separately testable.

1. **Large shape.** 3D noise sampled on the sphere makes continents, plains and mountain ridges. There are no seams because the noise is sampled in 3D.
2. **Sea level.** Set so the requested share of the surface is under water.
3. **Drainage.** Closed basins are found and either kept as lakes or given an outlet. Every land cell gets a downhill route to a lake or the sea.
4. **Erosion.** Flowing water cuts valleys, and steep slopes slump. Repeats with stage 3 until the set amount is reached.
5. **Rivers and lakes.** Cells with enough upstream area become rivers. Beds are carved, widths grow downstream, and water surface heights only ever fall along the flow.
6. **Fine detail.** Small bumps are added, but kept out of riverbeds and shorelines so they cannot block the flow.
7. **Climate.** Temperature comes from latitude and altitude. Moisture comes from distance to water and broad noise.
8. **Biomes.** Each land cell is scored against each biome's preferred climate. Scores are adjusted until area shares match, then tiny patches are merged into their neighbours.
9. **Ground surfaces.** Each cell gets blend weights for its biome's ground, cliff and shore surfaces.
10. **Vegetation.** Trees, rocks and plants are placed by biome rules.
11. **Walking map.** Cells are marked as described in section 10.
12. **Validate and save.** Section 12's checks run. A failed check blocks saving over a good planet.

## 7. Saved planet

`UTerragenPlanetAsset` contains the settings used, a content hash, heights, water, biomes, ground surfaces, vegetation, rivers and the walking map.

All of it stays in memory, about 17 MB for a 250 m planet, so any place on the planet can be asked about at any time. Only meshes and collision are made and thrown away as the camera moves. Much larger planets will need this loaded in pieces.

The game should store the content hash with its save files. If the planet is regenerated, saved cell IDs and building positions may no longer make sense, and the hash is how the game finds out.

## 8. Display, streaming and collision

- Tile meshes are built on worker threads from saved data and shown with Terragen's own lightweight component. Nothing is generated at this point, only unpacked.
- Detail is chosen by distance and screen size from the **camera**, not the character, so views from high above work without a loading screen.
- Short skirts on tile edges hide gaps between detail levels.
- Collision exists only on leaf tiles near a **streaming source**. The player is one by default, and the game can add others.
- Collision is built in the background, so an area is reported ready only once its collision exists. Spawning code must wait for that (R7).
- Terragen does not use Landscape, World Partition streaming or Unreal's Water plugin. All three assume a flat world or a fixed "up".

**Water.** Seas and lakes are surfaces at constant distance from the centre. Rivers follow the river network, falling as they go. All water uses Unreal's Single Layer Water shading with a Terragen material. The look is pale and calm, without screen-space or mirror reflections. Water has no solid collision.

## 9. Biomes and assets

### Making a biome

1. Press **New Biome** and type a name, or make a folder yourself under `/Game/Terragen/Biomes`. The folder's name is the biome's name.
2. Put assets in it: import, drag and drop, or download from Fab.
3. Press **Generate**.

Terragen sorts what it finds:

| Subfolder (optional) | Holds |
|---|---|
| `Ground`, `Cliff`, `Shore` | Textures or a material for that surface |
| `Trees`, `Bushes`, `GroundCover`, `Rocks` | Static meshes for that layer |

Subfolders always win. Anything left loose in the biome folder is sorted by name, then by size and shape. Spacing, density, slope limits and climate are worked out from the meshes and the biome's name. You can change any of them, and later scans keep your changes.

- **Packs that must stay where they are** can be linked to a biome instead of moved.
- **Missing parts are filled in.** A folder with trees but no ground textures uses built-in ground.
- **Materials work as ground** even without separate textures: Terragen renders them to textures once, in the editor.

### Built-in content

Simple ground textures, broadleaf and conifer trees, bushes, grass and rocks, made by scripts in this repository. Colours follow the art bible. It has no outside licence, so the plugin can be given away.

### What is stored

A `UTerragenBiome` data asset holds:

- Name, gameplay tag and map colour
- Preferred temperature and moisture ranges
- Three **surfaces**: ground, cliff and shore
- How many trees, bushes, rocks and ground plants grow per 100 m²
- A list of **scatter entries**, one for each mesh

**Surface:** base colour, normal and packed roughness/AO/height textures, plus tile size in metres, a tint and a saturation control. The tint lets any texture set, including Megascans, match the game's style. A plain colour works if textures are missing. All surfaces are matte.

**Scatter entry:**

| Field | Purpose |
|---|---|
| Mesh and share | One static mesh, and how common it is compared with others in its layer |
| Layer | Tall (trees), Waist-high (bushes), Ground cover (grass) or Rock |
| Spacing | Minimum distance between items |
| Scale range | Random size |
| Slope, altitude and shore distance ranges | Where it may appear |
| Upright amount | 0 = follows the ground, 1 = points straight up from the planet |
| Blocks walking, with radius | Whether it blocks cells in the walking map |
| Collision | On or off |
| Draw distance | Where it stops being drawn |

Meshes need lighter detail levels for distance, and the report warns about those that are too heavy. A **first detail level** field skips a mesh's heaviest levels without changing the asset. Vegetation is drawn without Nanite, because that proved three times faster on this PC.

Everything except ground cover is placed at bake time, saved, and has a permanent ID. Ground cover is worked out near the camera from the seed, is never saved, and never blocks walking.

**Asset cost rule.** The report lists each biome's unique textures and estimated texture memory, and warns past a set budget. Thousands of copies of one mesh are cheap compared with many different meshes.

### The first two test biomes

These assets are **only for testing**. The finished game may use none of them.

| | Deciduous forest (lowland) | Pine mountain (highland) |
|---|---|---|
| Where | Lower, warmer, wetter | Higher, colder, steeper |
| Surfaces | Forest Floor, Rock Cliff, River Stones | Pine forest ground, Rock Cliff (second version), Gravel Ground |
| Tall | Black Alder, European Hornbeam | Terragen's own pines, until real conifers are added |
| Waist-high | Lady Fern, Common Fern | Downy Willow, Lingonberry |
| Ground cover | Wild Grass | Tundra Grass |
| Rock and wood | Mossy Forest Boulder, Rotten Tree Stump | Tundra stones, Large Rock Shelf, Pine Tree Stump |

The pair is a good first test: they split naturally by altitude, so climate, slope and walkability are all exercised.

### Asset compatibility, tested 2026-12-28

| Asset | Result |
|---|---|
| Black Alder, European Beech, European Hornbeam (EpicVault) | Three meshes from each pack loaded in 5.8, with their materials |
| Megascans library | A sample of 8 assets (115 files) loaded in 5.7 and 5.8 |

- The library's materials need the `MSPresets` folder of the old Bridge plugin, which UE 5.3 has in `Engine/Plugins/Bridge/Content`. Without it their parent materials are missing. With it, every sampled material found its parent in both versions.
- Both sets now work as biomes in the test project. Two of the older presets give no ambient light, so their shaded sides are black. The [guide](GUIDE.md#when-something-looks-wrong) says how to fix that.

**Tree weight.** Triangles in one forest tree, by detail level after the first:

| Tree | Height | Detail levels | Far stand-in |
|---|---|---|---|
| Black Alder | 21 m | 124,000 / 65,000 / 33,000 / 9,900 / 4,300 | 8 |
| Hornbeam | 16 m | 473,000 / 156,000 / 58,000 / 17,700 / 9,200 | 8 |
| Beech | 48 m | 1,046,000 / 613,000 / 176,000 / 66,000 / 15,000 | 8 |

Alder is the best starting tree. Beech is too tall and heavy for the first planet. Terragen skips the heavy levels by itself: Alder starts at 9,900 triangles.

**Optimizing.** Not needed for these packs so far: with their full 8K textures they run at 75 fps or more. If a biome needs it, the script `optimize_foliage_gtx1650.py` caps texture sizes. It is not part of this repository. It was tested on small copies in 5.7 and 5.8. Run it on copies, never on the originals.

**Licensing rule.** Megascans and other Fab files are never committed to this repository, because it may become public. The plugin includes only our own work and CC0 assets.

## 10. Walking map

Terragen describes where walking is possible. It does not find paths.

Each leaf-level cell stores:
- Height
- Flags: too steep, deep water, shallow water, shore, blocked by vegetation
- Movement cost, from slope and biome
- **Region number.** Two cells can reach one another on foot only if their region numbers match. This gives a quick "is it possible at all?" answer.

The whole map stays in memory, about 6 MB at 250 m radius.

The terrain part is permanent. Only the vegetation flag changes, when an item is removed or restored. Region numbers are computed as if removable vegetation were absent, so clearing a tree never makes them wrong.

**Buildings.** The future building or navigation plugin keeps its own record of blocked cells, using Terragen's cell IDs, and checks both. Terragen does not know what a building is.

## 11. Interface for other plugins

Available in C++, and in Blueprint except where noted. Other plugins will rely on these, so change them with care.

**Finding the planet**
- `FindPlanetAt(Location)`: nearest planet

**Asking about a place**
- `GetUpVector(Location)`
- `SampleSurface(Location)`: ground position, normal, up, slope, altitude above sea level, biome, water depth, flow direction, cell ID and walking flags. Works anywhere on the planet, shown or not, and matches the solid ground to within 0.5 cm.
- `MakeLocalFrame(Location, Heading)`: flat local axes, for laying out a town grid
- `SampleFootprint(Center, Heading, Size)`: lowest and highest ground, steepest slope, water present and vegetation found. This is what a building needs to size its foundation or be refused.

**Walking map**
- `CellAt(Location)`, `CellCenter(Cell)`, `GetNeighbours(Cell)`, `GetCell(Cell)`
- `AcquireWalkMap()` (C++ only): read-only view, safe on worker threads. Vegetation changes publish a new version, so a running search never sees half a change.
- Event `OnWalkMapChanged(Cells)`

**Vegetation**
- `ClearVegetation(Footprint)`: removes items, returns their IDs and suppresses ground cover
- `RestoreArea(Footprint)`: puts back everything on cleared sites there
- `RemoveVegetation(IDs)` / `RestoreVegetation(IDs)`: single items, such as a felled tree
- `VegetationFromHit(Component, Item)`: which item a line trace hit
- `GetVegetationState()` / `SetVegetationState()`: compact data for the game's save file

**Streaming**
- `AddStreamingSource(Actor, Radius)` / `RemoveStreamingSource(Actor)`
- `IsReady(Location, Radius)` and event `OnAreaReady`
- `LoadAreaNow(Location, Radius)`: solid ground before returning, for spawning and teleports

**Rivers and lakes**
- `GetRiverNetwork()`: connected river and lake data, for later uses such as bridges, fishing or trade routes

## 12. Automatic checks after generation

| Check | Passes when |
|---|---|
| Seams | Shared edge points match exactly between tiles and faces |
| Rivers | Every river falls continuously and reaches a lake or the sea |
| Biome shares | Within 3 points of the request, or a warning explains why not |
| Walkability | The largest region covers at least 60% of dry land, or a warning is shown |
| Vegetation | Nothing in deep water, and spacing rules hold |
| Data | No invalid numbers, and the content hash is recorded |

## 13. Performance targets

For a 250 m planet on the current PC (GTX 1650 4 GB, Ryzen 5 3600, 32 GB RAM, Linux) at 1080p, with Nanite, Lumen and ray tracing off. The targets were set for built-in content. The last column is a much heavier forest of Megascans trees.

| Item | Target | Built-in content | Megascans |
|---|---|---|---|
| Generation in the editor | Under 5 minutes | 16 s | 16 s |
| Level start to standing on ground | Under 10 seconds | 0.2 s | 0.2 s |
| Whole frame while running at 6 m/s | 60 fps (16.7 ms) | 6.3 ms, longest 9.8 | 11.4 ms, longest 22.9 |
| Terragen's share of each frame | 8 ms or less, leaving room for people and buildings | 2 to 4 ms | 4 to **9 ms** |
| Longest stall caused by streaming | 5 ms | 1.1 ms | 1.7 ms |
| Planet asset on disk | Under 50 MB, without biome assets | **52 MB** | **54 MB** |
| Texture memory used by Terragen | Under 0.8 GB | 0.15 GB | **0.9 GB** |
| `SampleSurface` | Under 5 microseconds | 0.5 | 0.5 |

Bold means over the target. Only the two busiest Megascans views, by a river and on a peak, reach 8 ms or more. Softer shadows bring those down; see "Making it run fast" in the user guide.

Bigger planets cost time, memory and disk space, but not frame rate:

| Radius | 250 m | 564 m | 1,000 m | 2,600 m |
|---|---|---|---|---|
| Trip around at 6 m/s | 4.4 min | 9.8 min | 17 min | 45 min |
| Generation | 16 s | 50 s | 4 minutes | 24 minutes |
| Memory used by the editor while generating | | 2.9 GB | 4.7 GB | 11.5 GB |
| Planet data in the running game | 17 MB | 66 MB | 259 MB | 1.0 GB |
| Most memory used by the packaged game | 1.4 GB | | | 3.7 GB |
| Starting the packaged game until there is ground to stand on, read from disk | 3.5 s | | | 6.6 s |
| Planet asset on disk | 52 MB | 103 MB | 305 MB | 1.1 GB |
| Whole frame, at ten different views | 5 to 8 ms | 5 to 8 ms | 5 to 7 ms | 5 to 9 ms |

The 2,600 m planet has 30% sea, 149 lakes, 350 rivers and 734,000 trees. 500 NPCs find their way on it as they do on the small one, as long as they go up to 800 m: usually in 3 ms. The plain search used for testing takes seconds for a route of several kilometres, so the navigation plugin will need a coarse map for long journeys.

**In a new project:** Unreal 5.8 gives every new project Lumen, virtual shadow maps, Substrate and TSR anti-aliasing. Both test planets look right with all of them. But on this PC the built-in one takes 30 to 40 ms per frame, and the Megascans one 60 to 100. The Megascans one also crashed once because 4 GB of video memory was not enough. With the settings the [guide](GUIDE.md#making-it-run-fast) recommends, they take 7 to 9 and 11 to 14 ms. Ray tracing is also on by default, and could not be tested on this card.

---

# Part 2: Development plan

## 14. Project layout

```
terragen/
  Plugins/Terragen/           THE PLUGIN: copy this into the game
    Source/TerragenRuntime/   Grid, planet asset, display, streaming, interface
    Source/TerragenGenerator/ Generation stages (editor only, no UI code)
    Source/TerragenEditor/    Panel, biome folders, texture baking, report, command line
    Content/                  Built-in biomes, meshes, textures and materials
  Source/TerragenDev/         Test character, test NPCs, pathfinder, photo tour, tests
  TerragenDev.uproject        Test project, never shipped
  Tools/                      Scripts that make the built-in content
  docs/                       This file, the user guide and the technical design
  Content/                    Test levels and copies of real assets (ignored by git)
```

The generator is not included in the shipped game. Test NPCs and pathfinding live in the test project so that they never leak into the plugin.

- **Engines:** 5.8 (5.8.4) is used for daily work. 5.7 (5.7.4) must also build and pass tests at the end of every milestone. UE 5.3 is not supported.
- **Language:** C++, with Blueprint access to the interface
- **Tests:** Unreal automation tests, run without opening the editor window
- **Materials:** created by a script kept in the repository, so they can be rebuilt

## 15. Milestones

Each ends with something visible and a pass/fail gate, on both 5.8 and 5.7. We do not start the next until the gate passes.

### Milestone 0: Skeleton
Test project and empty plugin compile and load in UE 5.8 and 5.7.
**Gate:** builds from the command line, and one trivial test passes.
**Result:** passed on both.

### Milestone 1: A planet you can walk around
Grid, simple noise shape, saved asset, tile display, streaming, collision, readiness, and a test character with planet gravity.
**Gate:**
- Grid tests pass, including neighbours across all 12 cube edges and 8 corners
- The character walks all the way round, crossing face edges, without falling through or snagging
- No visible cracks
- Performance table filled in with real measurements

**Result:** passed on both. Eight walkers went all the way round, 1,571 m each, without falling through or being held up.

### Milestone 2: Navigation proof
The riskiest assumption, so it comes before scenery. Walking map and its interface go in the plugin. A simple pathfinder and test NPCs go in the test project.
**Gate:**
- A path is found between any two cells with the same region number, including across faces
- 50 NPCs walk to random places for 10 minutes with none stuck
- Test blocks dropped in their way make only the affected NPCs reroute
- Repeated with 500 agents, most without bodies, and the cost recorded

**If this fails, stop and rethink** before continuing.

**Result:** passed on both. With 500 NPCs, 50 of them solid, 37 blocks were dropped in the way and 217 NPCs went round them. None got stuck. Steering all 500 took 3.3 ms per frame. Finding a path usually took 3 ms, and half a second at worst, without holding up the game.

### Milestone 3: Believable land and water
Drainage, erosion, rivers, lakes, sea and water materials.
**Gate:** river and seam checks pass on 20 different seeds, and you approve the land shapes and water up close on at least three.
**Result:** the checks pass on both. **Your approval is still open.**

### Milestone 4: Biomes and ground materials
Climate, biome placement, borders and the terrain material.
**Gate:** shares are within 3 points on 20 seeds using two and four biomes, and the performance targets still hold.
**Result:** passed on both.

### Milestone 5: Vegetation
Scatter, ground cover, clearing, restoring and saved state.
**Gate:** clearing a site removes the right items and opens its cells, the state survives a save and reload, and targets still hold.
**Result:** passed on both with built-in content. Section 13 shows where Megascans trees go over.

### Milestone 6: Real assets and finish
Biome folders, the deciduous forest and pine mountain with real trees, presets, the settings panel, the generation report and a short user guide.
**Gate:** starting from an empty level, a new planet with real assets is made using only the settings panel, and it works in a packaged Linux build.
**Result:** passed on both. The panel test makes a biome from the Megascans packs, generates a planet, adds the sky and presses Play. Planets with real assets also run as packaged games.

### Later, in likely order
1. Planets beyond 2,600 m, after the hardware upgrade
2. Several planets in one level, and views from orbit
3. Streaming the walking map in pieces, needed before planets reach several kilometres in radius
4. Ground that wears to dirt where people walk (appearance only)
5. Multiplayer, if the game wants it

## 16. Risks

| Risk | Response | So far |
|---|---|---|
| Unreal's movement code misbehaves away from the "top" of the planet | Tested in Milestones 1 and 2, at the poles, equator and cube corners | Works everywhere |
| 4 GB of video memory is too little for real assets | Placeholders until Milestone 6, Low-Spec Optimizer, a texture budget in the report, 1K textures if needed | Enough for the two test biomes: 2.4 GB in use at most, desktop included |
| A 250 m planet feels tiny. Flat ground ends about 29 m away, and a 30 m hill drops out of sight at about 150 m | Expected. It tests the technology, and radius is a setting | Tested up to 2,600 m |
| 5.7 and 5.8 differ in places | Build and test both at every milestone, not at the end | The same tests pass on both |
| Collision arrives late and things fall through | Readiness signal, tested in Milestone 1 | The ground is solid 0.2 s after the level starts |
| Generated worlds are correct but dull | Visual approval is part of Milestones 3, 4 and 6 | Needs your eye |
| It works in the test project but not in a game | Try it with the settings Unreal gives new projects | Works. Some built-in leaves were black there, which is fixed |
| Real assets fill the disk | Copy only the ones the two test biomes need | 6.5 GB in `Content` |

**Borrowed code.** [openCitizen](https://github.com/adamkutak/openCitizen) has MIT-licensed planet code for UE 5.8, which is compatible with this repository's MIT licence. It may be used as reference. Any code copied from it keeps its copyright notice in `THIRD_PARTY.md`. Its art has separate licences and is not used.

## 17. Choices to confirm

These were decided while writing.

1. **Terragen does its own vegetation placement rather than using Unreal's PCG.** Earlier discussion assumed PCG. Doing it ourselves is simpler on a sphere, and gives every tree a permanent ID so buildings can clear it and saves can remember it.
2. **Terragen makes its own water rather than using Unreal's Water plugin**, which is built around flat landscapes and still marked experimental. Unreal's water shading is still used.
3. **Pathfinding is not in the plugin.** Terragen supplies the map, and a later navigation plugin searches it. A throwaway pathfinder in the test project proves the map works.
4. **The first planet has a 250 m radius.**
5. **Planets do not rotate or move during play.** The sun moves instead.
