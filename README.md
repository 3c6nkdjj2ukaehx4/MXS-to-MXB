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
them into a `tools` folder beside the program or a few folders above it (`terrained\` and `tracked\`
subfolders are fine). If they are somewhere else, the program asks where.

Run `build\Release\mxs2mxb.exe`. The first time, it asks for your MX Bikes folder under Documents
(`Documents\PiBoSo\MX Bikes`, not the game's program folder) and saves the answer in
`mxbikes_dir.txt` beside the executable. Delete that file to be asked again. It then asks for the track
folder (or drag one onto the program) and the quality, and installs the track into
`mods\tracks\mx simulator`, where the game lists it.

```
mxs2mxb.exe ["MX Simulator track folder"] ["output folder"] [--quality original|high|medium|low] [--name TrackName] [--tools <folder>]
```

With an output folder, nothing is installed: the track sources and the built track (`<name>\<name>`)
are left there.

| Quality | Scenery textures | Ground picture |
|---|---|---|
| original (default) | source size, rounded up to a power of two | 8192 pixels across |
| high | up to 2048 | 4096 |
| medium | up to 1024 | 4096 |
| low | up to 512 | 2048 |

A detailed track at original quality is large (SimBros Steeze Facility: about 240 MB).

## What is converted

| Converted | Not converted |
|---|---|
| Terrain heights and size | Start gate models, flaggers, lap boards |
| Ground textures and decals, painted into one picture | Roost effects, skybox, sounds, cameras |
| Sand, grass and gravel as MX Bikes materials | Per-texture friction values |
| Statues and billboards with their textures | Collision with objects (you ride through them) |
| Start gate, race centerline, finish, splits, pit stalls | Track cutting checkpoints |
| Sun and ambient light, track name | Normal and specular maps, animated textures |

Billboards, which always face the camera in MX Simulator, become two crossed panels. Only files inside
the track folder are used, so objects and ground textures that ship with MX Simulator are left out or
replaced by plain colours. The centerline is fitted through the checkpoints, so check it in TrackEd if
a section with few checkpoints looks wrong.

## Status

Tested on SimBrosSteezeFacility: all PiBoSo build steps succeed and the result opens correctly in
PiBoSo's Map Viewer. **Not yet tested inside MX Bikes.**

File format notes: [docs/FORMATS.md](docs/FORMATS.md). PNG support:
[lodepng](https://github.com/lvandeve/lodepng) (zlib license).
