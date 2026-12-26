# MXS-to-MXB

Turns an **MX Simulator** track into an **MX Bikes** track and puts it in your game for you.

Going the other way? Use [MXB-to-MXS](https://github.com/3c6nkdjj2ukaehx4/MXB-to-MXS).

## What you need

- Windows
- MX Bikes
- An MX Simulator track as a normal folder. Open it and you should see a `terrain.hf` file inside.
- **PiBoSo's track tools.** Download "track tools" from the
  [MX Bikes downloads page](https://www.mx-bikes.com/?page=downloads) and unzip them into a folder
  called `tools` next to `mxs2mxb.exe`.

Locked tracks (`.scram`) do not work, and never will. Creators protect their work for a reason.

## How to use it

1. Double-click `mxs2mxb.exe`.
2. **First time only:** it asks for your MX Bikes folder **in Documents**. It is usually
   `Documents\PiBoSo\MX Bikes`. This is *not* the folder where the game is installed.
   Press Enter if the one it suggests is right.
3. Drag your MX Simulator track folder onto the window and press Enter.
4. Pick a quality. If you are not sure, just press Enter.
5. Wait until it says **Track ready**. This can take a few minutes.
6. Start MX Bikes. Look for the track under **mx simulator** in the track list.

That is it. You do not need to copy any files.

If it asks where the track tools are, type the folder you unzipped them into. If it asks where MX Bikes is
installed, type the game's program folder (the one with `mxbikes.exe`). It needs that for the sky and
normally finds it by itself through Steam.

## Quality

| Pick | What you get |
|---|---|
| **1 – Original** (default) | Sharpest. Biggest files, slowest to load. |
| 2 – High | A bit smaller |
| 3 – Medium | Smaller again |
| 4 – Low | Smallest and fastest, but blurry |

If the game stutters, crashes or takes too long to load, convert the track again with a lower number.

## What you get

| Comes across | Does not come across |
|---|---|
| Jumps and ground shape | Dirt spray effects, sounds, cameras |
| Ground textures, ruts and painted lines | Start gate model, flaggers, lap boards |
| Trees, buildings, banners and other objects | Shine and bump effects, moving textures |
| Start gate position, finish and lap timing | |
| The sky (the normal MX Bikes sky if the track has none) | |

Good to know:

- You can ride **through** trees and other objects.
- Flat pictures that always face you in MX Simulator (often trees) become two crossed panels.
- Things that come with MX Simulator itself, not with the track, are left out.

## Problems

**The track is not in the list.** Restart MX Bikes. Check that there is a folder with your track's name
in `Documents\PiBoSo\MX Bikes\mods\tracks\mx simulator`.

**It saved the wrong game folder.** Delete `mxbikes_dir.txt` (next to `mxs2mxb.exe`) and run it again.

**The race line looks wrong somewhere.** It is worked out from the track's checkpoints. Where there are
few of them, fix it in PiBoSo's TrackEd.

## For developers

Build with Visual Studio 2022 and CMake. The program ends up at `build\Release\mxs2mxb.exe`.

```
cmake -S . -B build
cmake --build build --config Release
```

Command line, to skip the questions:

```
mxs2mxb.exe ["track folder"] ["output folder"] [--quality original|high|medium|low] [--name TrackName] [--tools <folder>]
```

Giving an output folder installs nothing. The track files (heightmap, masks, ground picture) and the
built track are left there. After editing them, `build.bat` rebuilds the terrain, but without the objects;
run the converter again to get those back.

File format notes are in [docs/FORMATS.md](docs/FORMATS.md). PNG support is
[lodepng](https://github.com/lvandeve/lodepng) (zlib license).

Only convert tracks you have permission to use, and do not share someone else's work without asking.
