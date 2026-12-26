# Track file formats

Notes used by the converters. MX Simulator details come from analysing how `mxsim.exe` loads plain
track folders. MX Bikes details come from PiBoSo's public
[track creation guide](https://docs.piboso.com/wiki/index.php/MXB_Track_Creation_Guide), their
example track and tools, and inspection of unprotected track files. No protection or locking scheme
(`.scram`, MX Bikes track locking) was examined.

## MX Simulator (plain track folder)

Units are feet. x = east (image column), z = south (image row), y = up.

| File | Content |
|---|---|
| `terrain.hf` | `n spacing min max`; grid is `(2<<n)+1` square, world width `(2<<n)*spacing` |
| `terrain.png` | 16-bit greyscale; height = `min + v/65535*(max-min)` |
| `tilemap` | one byte per cell, square; indexes the `tileinfo` blocks / `texturelist` lines |
| `tileinfo` | per ground type: friction, roll resistance, texture, roost, then `addtile` |
| `texturelist` | base texture followed by further textures |
| `shading.ppm` | multiplied with the ground texture |
| `timing_gates` | `startinggate:` position + angle (facing `(-sin a, -cos a)`), `checkpoints:` width, centre, direction x width; `firstlap:` / `normallap:` indices, last one is the finish |
| `lighting`, `desc` | sun vector/colours, track name |

## MX Bikes

Units are metres. x = east, z = north, y = up. Headings are clockwise from north.

### `.trh` (compiled physics terrain)

```
"TRH\0"  u32 nx  u32 nz
i16 height[nz][nx]          value - 32768, south row first
f32 size_x  f32 height_scale  f32 size_z   u32 0 0 0
u32 materials { u32 id, f32 thickness, u32 w, u32 h, u8 mask[w*h] }   (south row first)
u32 surfaces  { u32 type, u32 w, u32 h, u8 mask[w*h] }
... race data, centerline, start centerline
```

Materials: grass 4, sand 5, soil 7, soft soil 10, compact soil 11, gravel 12.
Surfaces: pit 1, off 4, start 5.

A centerline is `u32 count` followed by 60-byte records:
`u32 type (0 straight, 1 curve), f32 length, radius, angle, height, start distance, 3x3 matrix`.
The matrix rows are `(right.x, fwd.x, x)`, `(right.z, fwd.z, z)`, `(0, 0, 1)`. Positive radius turns right.

### `.rdf`

`starting_grid` is the start gate and `pit_lane` the pit stalls. Stalls are given as `long` (distance
along the centerline), `lat` (positive to the right) and `angle` (relative to the centerline heading).

### Building a track

```
terrained.exe track.hmf name/name.map params.ini
terrained.exe track.tht name/name.trh trh_params.ini     (trh_params.ini needs type=3)
tracked.exe -merge name/name.trh cl name.tcl sa name_start.tcl
```
