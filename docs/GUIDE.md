# Terragen user guide

Terragen turns folders of your own meshes, textures and materials into a whole planet you can walk around. You pick settings and press one button. There is no painting and no sculpting.

- [Install](#install)
- [Your first planet](#your-first-planet)
- [Making a biome](#making-a-biome)
- [Changing a biome](#changing-a-biome)
- [Planet settings](#planet-settings)
- [Walking on it](#walking-on-it)
- [Day and night](#day-and-night)
- [Making it run fast](#making-it-run-fast)
- [When something looks wrong](#when-something-looks-wrong)
- [For other plugins and game code](#for-other-plugins-and-game-code)

## Install

Works with Unreal Engine 5.7 and 5.8.

1. Copy the `Plugins/Terragen` folder into your project's `Plugins` folder.
2. Open the project and say yes when Unreal offers to build it.

If your project has only Blueprints, Unreal can't build plugins for it. Add any C++ class once (**Tools > New C++ Class**), then open it again.

## Your first planet

Terragen comes with simple ground, trees, grass and rocks, so this works before you add anything.

1. **File > New Level > Empty Level.** The other templates come with a flat floor and a sun of their own.
2. **Tools > Terragen Planet Builder.**
3. Press **Generate Planet**. The standard 250 m planet takes under a minute.
4. Press **Add Sun and Sky**.

The planet is turned so that a dry, fairly flat place is at the middle of your level, with up pointing the normal way there. If the level has no Player Start, one is added there, so you can press **Play** straight away. Fly around it as you would any level, then save the level.

Generating again with the same **Name** updates that planet everywhere it is used. A new name makes a second one. If the new land comes up around your camera, Terragen lifts the camera out of it.

## Making a biome

A biome is a folder. Its name is the biome's name.

1. In the Terragen panel, type a name such as `Pine Mountains` and press **New Biome**. Or make a folder yourself inside `Content/Terragen/Biomes`.
2. Put things in it: drag files in, import them, or move an asset pack's folder there in the Content Browser.
3. Press **Generate Planet**. Every biome folder is used, each covering an equal share of the land.

### Sorting

A new biome has subfolders. Using them is optional, but whatever is in one always wins:

| Subfolder | What goes in it |
|---|---|
| `Trees`, `Bushes`, `GroundCover`, `Rocks` | Static meshes |
| `Ground` | Textures or a material for flat ground |
| `Cliff` | The same, for steep ground |
| `Shore` | The same, beside and under water |

Anything left loose is sorted by its name (`oak`, `boulder`, `fern`, `gravel`), and if that says nothing, by its size and shape. The report lists where everything went.

**Whatever is missing is filled in.** A biome with trees but no ground textures gets Terragen's own ground. An empty folder still makes a complete biome.

### Textures

Give the files of one surface the same name with these endings. `T_Moss_Color`, `T_Moss_Normal` and `T_Moss_ORM` belong together.

| Map | Endings that work |
|---|---|
| Colour (the only one you need) | `_Color`, `_BaseColor`, `_Albedo`, `_Diffuse`, `_D` |
| Normal | `_Normal`, `_N`. `_NormalGL` for OpenGL normals |
| Packed | `_ORM`, `_ORD`, `_ORH`, `_ARM`, `_RAO`, `_MRO` and similar: O or A is occlusion, R roughness, M metallic, D or H height |
| Separate | `_Roughness`, `_AO`, `_Height` |

They should repeat without a seam. Any size works, because Terragen copies them all to one size.

**Materials work as ground too.** Put one in `Ground`, `Cliff` or `Shore`, and Terragen turns it into textures. Materials that depend on the world position, such as automatic landscape materials, don't come out right.

### Packs that must stay where they are

Some packs break when moved. Leave them alone, press **Edit** beside the biome, and add their folders to **Linked Folders**.

### Meshes

- **Static meshes** only. Skeletal ones are skipped, and the report says so.
- Terragen turns on **Used with Instanced Static Meshes** in their materials, because Unreal can't scatter them otherwise. The report lists the ones it changed. It changes nothing else in your assets.
- The mesh's lowest middle point should be where it touches the ground.
- **Collision:** a tree needs a simple collision shape round its trunk, or players walk through it. NPCs go round it either way. Leave **Collision Complexity** on **Project Default** and set **LOD for Collision** to a coarse level, so that a third-person camera can tell when branches are in the way without costing much.
- **Detail levels** matter more than anything else for speed. Aim for under 12,000 triangles close up for a tree, 5,000 for a bush or rock and 700 for grass, with lighter levels for further away. If the first levels are heavier than that, Terragen skips them.

## Changing a biome

Terragen guesses everything from the meshes and the biome's name, and every guess can be changed. Press **Edit** beside the biome.

| Setting | What it does |
|---|---|
| Trees, Bushes, Rocks, Ground Cover | How many per 100 square metres. 0 means none |
| Temperature, Moisture | Where on the planet it is found. High ground and the poles are cold; land near water is moist |
| Ground, Cliff, Shore | Textures, how many metres one repeat covers, tint, saturation and brightness |
| Scatter | One entry per mesh: how common it is, its size range, spacing, which slopes and heights it likes, whether it blocks walking |

Tint and saturation are the quickest way to make assets from different places look like they belong together.

**Your changes stay.** Generating again adds new assets and drops deleted ones, but never changes a value that is already there. To start a biome's guesses over, delete the biome asset (named after the folder) and press **Rescan Folders**.

## Planet settings

Every setting explains itself when you hover over it. The ones worth knowing first:

| Setting | |
|---|---|
| Seed | Each number is a different world. The same seed, settings and assets give the same planet |
| Radius | 250 m takes about 4 minutes to jog around. Up to 2,600 m, which takes 45 minutes. Generating takes about 20 seconds and 50 MB of disk space at 250 m, 4 minutes and 300 MB at 1,000 m, and 24 minutes, 1.1 GB and 10 GB of free memory at 2,600 m |
| Relief | From the deepest sea floor to the highest peak |
| Ruggedness, Erosion | Sharp mountains or worn, gentle ones |
| Water Coverage, Rivers, Lakes | 0 turns each one off |
| Biomes | Leave empty to use every biome folder equally. Or list the ones you want with a share each: 2 covers twice as much land as 1 |
| Biome Patch Size | How wide one area of a biome is |
| Climate Influence | 1 puts biomes only where their climate fits, 0 anywhere |
| Max Walkable Slope, Max Wading Depth | Where NPCs may walk |

**Save Preset** keeps a set of settings. Choose it under **Load Preset** to use it again.

Read the **report** after generating. It says how big everything came out, what Terragen decided for you, and which meshes will be slow.

## Walking on it

On a sphere, "down" is a different direction everywhere, so a standard Unreal character slides off. Its movement component needs to be told which way gravity points, every frame:

```cpp
const FVector Up = Planet->GetUpVector(GetActorLocation());
GetCharacterMovement()->SetGravityDirection(-Up);
```

**Third person.** Unreal's Third Person template has the same problem in its controls and its camera, which also take "up" to be one fixed direction. It works near the top of the planet and goes wrong further round. Three things have to follow `GetUpVector` instead:

- the direction of gravity, as above,
- the directions that the keys walk in, which are level with the ground where the player stands,
- the camera, which turns around that up and not around the world's.

`Source/TerragenDev/Private/TerragenWalker.cpp` in this repository is a complete example of a character seen from behind. Copy it as a start for your own. Open `TerragenDev.uproject`, make a planet and press **Play** to try it: mouse to look, wheel to zoom, W A S D to walk, Caps Lock to switch between walking and running, Space to jump. Holding Shift also runs. In the console, `Walker.WalkSpeed` and `Walker.RunSpeed` change the speeds in metres per second, and `Walker.MouseSpeed` and `Walker.MouseSmoothing` how the mouse feels.

The player is a plain cylinder unless the project has Unreal's mannequin in `Content/Characters`. **Add > Add Feature or Content Pack > Third Person** in the Content Browser puts it there.

**Feet that stay put.** Every walking or running animation is made for one speed. At any other speed the feet slide, unless the animation plays faster or slower to match. Mixing a walk with a run also slides, because their feet touch down at different times. The mannequin's walk is made for 3 m/s and its run for 6 m/s, so the example picks one of the two and sets its playing speed from how fast the character really moves. Animations also expect a flat floor. `TerragenWalkerAnim.cpp` looks for the ground under each foot and bends the legs to reach it.

**A smooth camera.** Move it after the character has moved (`CalcCamera` does), let it follow with a small delay, and spread mouse movement over a few frames. Turn off Unreal's own **Enable Mouse Smoothing** in the project's input settings, which makes turning uneven.

**Wait for the ground.** The land around each player becomes solid a moment after the level starts. Call `IsReady` or use the `OnAreaReady` event before letting anyone fall. Before a teleport, `LoadAreaNow` makes a place solid at once.

## Day and night

The sun lights one side of the planet at a time, so on a small one you can walk into the night in a few minutes. Rotate the sun to move the day.

**Add Sun and Sky** is only a simple start. If you bring your own sky, two things matter on a planet:

- On the sun, turn on **Per Pixel Atmosphere Transmittance**. Otherwise Unreal dims it by its height above the *top* of the planet, and the underside never sees daylight.
- Use a **Terragen Sky Light** instead of an ordinary Sky Light. It stays with the viewer, so everyone gets the light of the sky above them. An ordinary one spreads the light from where it stands over the whole planet.

## Making it run fast

All times below are from a GTX 1650 with 4 GB at 1080p. 60 frames per second leaves 16.7 ms for each.

1. **Change the settings Unreal gives every new project.** They are made for much stronger cards. Terragen looks right with them, but the built-in planet takes 30 to 40 ms per frame. A planet full of Megascans takes 60 to 100, and can crash because the card's memory is full. After this step and the next, the two take 7 to 9 and 11 to 14. Put these lines in `Config/DefaultEngine.ini`:

   ```ini
   [/Script/Engine.RendererSettings]
   r.DynamicGlobalIlluminationMethod=0
   r.ReflectionMethod=0
   r.AntiAliasingMethod=2
   r.Shadow.Virtual.Enable=0
   r.RayTracing=False
   r.GenerateMeshDistanceFields=False
   ```

   | Turning this off | Saves on the built-in planet |
   |---|---|
   | Lumen, Unreal's bounced light and reflections (the first two lines) | 11 to 16 ms |
   | TSR, its heavier anti-aliasing (the third) | 7 ms |
   | Virtual shadow maps | 4 to 6 ms |

   Method 2 instead of 0 in the first two lines gives simpler bounced light for 0.8 ms and simpler reflections for 0.4 ms. The reflections suit lakes well.

   The report warns you if your project still has the heavy settings and your card is small.
2. **If nothing in your game uses Nanite, turn it off: about 3.5 ms per frame.** Unreal spends that as soon as one mesh with Nanite is loaded, even if it isn't drawn with Nanite. Many downloaded trees have it. In the same file:

   ```ini
   [SystemSettings]
   r.Nanite=0
   ```

   Terragen never draws plants with Nanite unless you set `Terragen.Nanite=1`. On this card, leaves drawn with Nanite took three times as long.
3. **Shadows.** `r.Shadow.MaxCSMResolution=1024` under `[SystemSettings]` saves up to 2 ms for slightly softer shadows. On the sun itself, fewer cascades and a shorter shadow distance help most.
4. **Big textures.** The report estimates each biome's video memory. 2048 is plenty for a plant; set **Maximum Texture Size** on larger ones.
5. On the planet actor, under **Performance**: **Vegetation Distance**, **Ground Cover Distance**, **Wind Distance** and **Detail Distance**.
6. Fewer different meshes beats fewer plants. A thousand copies of one tree are cheap.

`Terragen.FrameBudget` is how many milliseconds per frame Terragen may spend showing new land (1.5). Raise it if things appear too late at high speed, lower it if you see hitches.

## When something looks wrong

| What you see | Why, and what to do |
|---|---|
| Plants or rocks are plain grey | Something their material needs is missing. The report names the files. Megascans downloaded with the old Bridge plugin need its `MSPresets` folder, for example. Add the files and generate again |
| The report says a file could not be read | It is damaged, or was saved by a newer Unreal: 5.7 can't open what 5.8 has saved. Terragen leaves such files alone |
| Plants or rocks are black in the shade | Their material says that no ambient light reaches them. In the parent material, connect a constant 1 to **Ambient Occlusion**. Some older Megascans presets have this |
| You fall through the ground when you press Play | The Player Start is under the ground. Move it up, or delete it and generate again: Terragen adds one in a good place |
| Unreal closes with "Out of memory" | The graphics card's memory is full. Lighter project settings help most, then smaller textures: see [Making it run fast](#making-it-run-fast) |
| Trees stand too deep or float | Change **Sink** in the biome's scatter entry, or the mesh's pivot |
| A texture is on the wrong surface | Move it into `Ground`, `Cliff` or `Shore`, or choose it by hand in the biome |
| Far too many or too few of something | Change the density in the biome, or the **Share** of one mesh |
| A biome is tiny or missing | Its climate barely exists on this planet. Widen its Temperature and Moisture, or lower **Climate Influence** |
| It is dark on one side | That is night. If the sun never lights the underside, see [Day and night](#day-and-night) |
| The ground is almost black in the shade | Some scanned grounds are very dark to begin with. Raise that surface's Brightness and generate again |
| Fewer lakes than you asked for | They need gentle land a little above the sea. Try less Ruggedness, more Relief or another Seed. The report says how many fitted |
| The ground has no colour variation | The material was baked without a graphics card, on the command line. Generate from the editor window |

## For other plugins and game code

Everything is on the planet actor, in C++ and Blueprint. `FindPlanetAt` gives you the nearest one.

| To do this | Use |
|---|---|
| Know what is somewhere | `SampleSurface`: ground position, slope, biome, water depth, height above the sea |
| Lay out a town | `MakeLocalFrame` gives flat axes at a spot; `SampleFootprint` says how uneven a building site is |
| Clear a building site | `ClearVegetation`, and `RestoreArea` when the building goes |
| Fell one tree | `VegetationFromHit` after a line trace, then `RemoveVegetation` |
| Save the game | Store `GetVegetationState`, and give it back with `SetVegetationState` |
| Find paths | `AcquireWalkMap` in C++: which cells can be walked, how hard they are, and which are connected. Safe on any thread. `OnWalkMapChanged` says what to look at again |
| Keep ground solid around an NPC with physics | `AddStreamingSource`. NPCs that only follow the walking map don't need it |

Cell IDs and vegetation IDs stay the same until the planet is generated again. Save the planet's content hash with your game, so you can tell when that has happened.

**From the command line**, for build machines:

```bash
UnrealEditor-Cmd "$PWD/MyGame.uproject" -run=TerragenGenerate -Planet=MyPlanet -Settings="(Seed=4,Radius=300)" -Report=report.txt
```

`-Preset=/Game/Terragen/MyPreset` starts from a saved preset instead.
