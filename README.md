# MXS-to-MXB

Converts an MX Simulator track into an MX Bikes track. The reverse direction is
[MXB-to-MXS](../../../MXB-to-MXS).

## Protected tracks

Only plain, unpacked track folders are read. `.scram` and other protected tracks are not supported and
will not be: creators protect their tracks for a reason. Only convert tracks you have permission to
use, and do not redistribute someone else's work without their consent.

## Build

Windows with Visual Studio 2022 and CMake:

```
cmake -S . -B build
cmake --build build --config Release
```

## Use

MX Bikes tracks are compiled by PiBoSo's own track tools, which are not included here. Download
"track tools" from the [MX Bikes downloads page](https://www.mx-bikes.com/?page=downloads) and unzip
them into a folder (it may contain `terrained\` and `tracked\` subfolders).

```
build\Release\mxs2mxb.exe "path\to\MX Simulator track folder" "path\to\output" --tools "path\to\tools"
```

The finished track is `output\<name>\<name>\`. Copy that inner folder into
`Documents\PiBoSo\MX Bikes\mods\tracks`. The outer folder holds the track sources (heightmap, masks,
ground texture, centerlines), which you can edit and rebuild with `build.bat`. Without `--tools` only
the sources are written.

## What is converted

| Converted | Not converted |
|---|---|
| Terrain heights and size | 3D models (statues, billboards, gates, vegetation) |
| Ground textures and shading, baked into one 4096x4096 texture | Decals, roost effects, skybox |
| Sand, grass and gravel as MX Bikes materials | Per-texture friction values |
| Start gate, race centerline, finish, splits, pit stalls | Track cutting checkpoints |
| Sun and ambient light, track name | Cameras, sounds |

The centerline is fitted through the MX Simulator checkpoints, so check it in TrackEd if a section
with few checkpoints looks wrong. Textures that ship with MX Simulator are replaced by plain colours.

## Status

Tested on SimBrosSteezeFacility: all three PiBoSo build steps succeed, and converting the result back
gives identical heights and the same gate positions. **Not yet tested inside MX Bikes.**

File format notes: [docs/FORMATS.md](docs/FORMATS.md). PNG support:
[lodepng](https://github.com/lvandeve/lodepng) (zlib license).
