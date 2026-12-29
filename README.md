# Terragen

An Unreal Engine plugin that turns folders of your own meshes, textures and materials into a complete spherical planet: hills, rivers, lakes, seas, biomes and vegetation. Pick settings, press a button, walk all the way round it.

- **No painting or sculpting.** A planet is made entirely from settings and a seed.
- **Your assets.** Make a folder named after a biome, put anything in it, and Terragen sorts it and scatters it. Nothing is tied to one asset library.
- **Works with no assets at all.** Simple built-in ground, trees, grass and rocks make a complete planet straight away.
- **Made once, loaded quickly.** The finished planet is saved with your project. Players never wait for generation, and the land never changes shape.
- **Ready for crowds.** Every planet has a baked walking map that any pathfinder can search from any thread.
- **Made for modest computers.** Developed on a GTX 1650 with 4 GB of video memory.

Works with Unreal Engine 5.7 and 5.8. So far it has only been built and tested on Linux.

## Start here

1. Copy `Plugins/Terragen` into your project's `Plugins` folder and open the project.
2. Make an empty level, then open **Tools > Terragen Planet Builder**.
3. Press **Generate Planet**, then **Add Sun and Sky**, then **Play**.

The **[user guide](docs/GUIDE.md)** covers making biomes, settings, walking, speed and use from game code.

## What is in this repository

| | |
|---|---|
| `Plugins/Terragen` | The plugin. This is all a game needs |
| `docs/GUIDE.md` | How to use it |
| `docs/SPEC.md` | What it is meant to do, and why |
| `docs/ARCHITECTURE.md` | How the code works |
| `Source/TerragenDev`, `TerragenDev.uproject` | A test project: a character that can walk on planets, test NPCs, a pathfinder and the automatic tests |
| `Tools` | Scripts that run the tests and make the built-in content |

Terragen covers terrain only. NPCs, buildings, weather and game rules belong to other plugins, which ask Terragen about the land.

## Running the tests

```bash
Tools/test.sh /path/to/UE_5.8
```

This builds the test project and runs every test in about five minutes. It works with 5.7 too, in a copy under `Saved`, because two Unreal versions can't share built files.

## Licence

[MIT](LICENSE). All built-in content was made for Terragen by the scripts in `Tools`. Assets from Megascans, Fab or any other library are not included and must not be added to this repository.
