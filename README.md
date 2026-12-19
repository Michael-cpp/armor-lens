# armor-lens (prototype)

Extracts World of Tanks armor collision models straight from the game's packages and shows them.
Proof of concept: C++17 with no dependencies and a static runtime (portable exe).

It reads your own game installation. No game files are included in this repository.
Not affiliated with or endorsed by Wargaming.

```
build.bat
build\armor-lens.exe "<game dir>" --list [nation]
build\armor-lens.exe "<game dir>" A69_T110E5 out [--chassis N] [--turret N] [--gun N]
```

`build.bat` needs the Visual Studio 2022 C++ build tools and CMake 3.20 or later.

`--list` prints every vehicle (from each nation's `list.xml`) with its tier and class. Nations:
china, czech, france, germany, italy, japan, poland, sweden, uk, usa, ussr.

Exporting a vehicle writes:
- `out/<id>.html`: a self-contained WebGL viewer that embeds **all modules**. You pick the chassis,
  turret and gun in the panel; the gun list follows the selected turret. Surfaces are colored by
  thickness, either on a linear scale or **by rank**, where each distinct value gets its own step
  and is listed in the legend. "Highlight primary armor" dims everything except the
  `primaryArmor` groups. Hovering shows the part, component, group, thickness and primary flag.
- `out/<id>.obj`: one configuration, picked with `--chassis/--turret/--gun` (0-based, as printed).
  The default is the last entry of each, which is usually the top module.

## Where the data lives (EU client, December 2026)

| What | Where |
|---|---|
| Collision meshes | `res/packages/vehicles_level_NN-partK.pkg` → `vehicles/<nation>/<id>/collision_client/{Chassis,Hull,Turret_XX,Gun_XX}.havok`. The parts of one tank can be split across several `-partK` packages. |
| Vehicle definition | `res/packages/scripts.pkg` → `scripts/item_defs/vehicles/<nation>/<id>.xml` (BigWorld packed XML). The nation folder is `usa` here, but `american` in the vehicles path. |

`.pkg` files are plain ZIP files with every entry *stored* (no compression), so no zlib is needed.
The HD package is not needed for collision models.

The vehicle XML supplies:
- part paths: `<component>/hitTester/collisionModelClient` (`.model`, swap the extension for `.havok`)
- placement: `chassis/*/hullPosition`, `hull/turretPositions/turret`, `turrets0/*/gunPosition`, each relative to the part before it
- thickness: `<component>/armor/armor_N` in mm (gun groups may have child nodes; the value is the node text)

## `.havok` = Havok 2020 binary tagfile (`TAG0`, SDK `20200200`)

Chunks use a big-endian u32 header (top 2 bits are flags, the low 30 bits are the size including the 8-byte header) followed by a 4-char tag:

```
TAG0 { SDKV, DATA, TYPE { TST1, TNA1, FST1, TBDY, TPAD }, INDX { ITEM } }
```

- `TST1` / `FST1`: null-separated type names and field names.
- `TNA1`: type count, then for each type a name index and template args (`t*` points to a type, `v*` holds a value).
- `TBDY`: one record per type: `index, parent, flags`, then the optional fields
  `format(0x1) subtype(0x2) version(0x4) size+align(0x8) absFlags(0x10) members(0x20) interfaces(0x40) attr(0x80)`.
  Each member is `name, flags, offset, type`. Offsets are absolute within the object.
- The integers are Havok varints: the leading bits of the first byte set the length (1, 2, 3, 4, 5, 8 or 9 bytes, big-endian).
- `ITEM`: 12-byte records `(type | flags<<24, offset into DATA, count)`. **Every pointer and array in DATA
  (hkArray, hkRelArray, hkRelPtr, hkStringPtr, hkRefPtr) is stored as a u32 item index.**

Object graph inside a part file:

```
hkRootLevelContainer → hkMemoryResourceContainer.resourceHandles[]
  "Collision Physics Data"  hknpPhysicsSystemData   ← armor model (this is what we use)
      bodyCinfos[]: name "s_armor_N" / "s_surveyingDevice" / "s_leftTrack" / "s_gun" ...,
                    shape = hknpCompressedMeshShape, position, orientation
  "HKBodyFlagsData"         per body: normalMatKind (equals N for armor_N), destroyedMatKind
  "Physics Physics Data"    convex decomposition used for physics (hknpCompoundShape of hknpConvexShape)
  "Trigger Physics Data"    single trigger volume
```

### hknpCompressedMeshShape → triangles (hkcdStaticMeshTree)

- `meshTree.domain`: the AABB of the whole mesh.
- Shared vertex (u64): x = bits 0–20, y = bits 21–41, z = bits 42–63, mapped linearly onto the domain
  (`min + q * (max-min) / (2^bits - 1)`).
- Each section has `codecParms[6]` = offset xyz and scale xyz. A packed vertex (u32) has x = 11 bits, y = 11 bits and z = 10 bits,
  and decodes to `offset + q * scale`.
- Section primitive `indices[4]`: an index below `numPackedVertices` → `packedVertices[firstPackedVertexIndex + i]`;
  any other index → `sharedVertices[sharedVerticesIndex[firstSharedVertexIndex + i - numPacked]]`.
  A primitive is a quad (triangles 0-1-2 and 0-2-3), or a triangle when `i2 == i3`.
  Indices `DE AD DE AD` mark a deleted primitive, which is not counted in `numTriangles` and must be skipped.
- Check: the decoded triangle count equals `numTriangles` for every body. Tested on all 1,279 vehicles in the EU client
  (December 2026): 1,277 export; the other 2 ship without any collision files.

## Layout

- `src/pkg.*`: `.pkg` (stored zip) reader and package index
- `src/packed_xml.*`: BigWorld packed XML reader
- `src/havok_tag.*`: generic Havok tagfile reader (types, items, field access by name)
- `src/collision.*`: armor mesh extraction (compressed mesh decoding)
- `src/main.cpp`: CLI that assembles the vehicle and writes OBJ and HTML
- `viewer/viewer_template.html`: WebGL viewer; the exporter puts the model data into it
- `research/`: the Python scripts used to reverse-engineer the format (`tagreader.py`, `export.py`, `render.py`, `pxml.py`, ...).
  They read files you extract from the game yourself.

## Not done yet (prototype limits)

- Only `turrets0` is read. Vehicles with a second turret set are not handled.
- Gun pitch, turret yaw and hull/turret yaw limits are not applied.
- Internal modules (ammo rack, engine, …) are not extracted. They may be in the other physics
  systems or in the `collision/` (server) models.

## License

Copyright (C) 2026 Michael-cpp

This program is free software: you can redistribute it and/or modify it under the terms of the
GNU Affero General Public License as published by the Free Software Foundation, either version 3
of the License, or (at your option) any later version. See [LICENSE](LICENSE).

World of Tanks and its game data are property of Wargaming. This project contains none of it;
it only reads a game installation you already have.
