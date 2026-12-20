# armor-lens (prototype)

Extracts World of Tanks armor collision models straight from the game's packages and shows them.
Prototype: C++17, portable single executables for Windows, Linux and macOS.

It reads your own game installation. No game files are included in this repository.
Not affiliated with or endorsed by Wargaming.

## The app

```
armor-lens [game dir] [vehicle id]
armor-lens --check-all [game dir]
```

A native app: [sokol](https://github.com/floooh/sokol) for the window and graphics (Direct3D 11 on
Windows, Metal on macOS, OpenGL 4.1 on Linux) and [Dear ImGui](https://github.com/ocornut/imgui) for the UI.
Everything you see (vehicle images, flags, class icons, backgrounds, fonts, vehicle names) is read
from your game installation at runtime.

**Setup.** On first start, or when the saved folder is no longer valid, the app asks for the game
folder. It looks in the usual install locations, offers a native "Browse..." dialog (zenity or
kdialog on Linux) and checks the folder as you type, showing the client version and language.
The folder is remembered in `armor-lens.ini` next to the exe; "Settings" changes it.

**Tech tree.** Laid out like the game's: the nation flags on the left, a tier ruler with arrows on
top, the research tree from the game's own layout files (`gui/flash/techtree/<nation>-tree.xml`),
scrolling horizontally (mouse wheel, drag or arrows), with vehicle names in the client's language.
Below it, a strip with two rows aligned to the tiers: premium vehicles (`<nation>-premium.xml`) and
other vehicles that are in no tree (event, collector and removed vehicles; tutorial dummies and
similar technical entries are left out). "Search vehicle" finds any vehicle and jumps to it.
Click a vehicle to open it.

**Viewer.** "< Tech tree" or Esc goes back to the same nation and position.
- **Model** panel: chassis, turret and gun pickers (the gun list follows the turret), part toggles,
  triangle edges, "highlight primary armor", and colors by thickness scale or **by rank** (each
  distinct value gets its own step, listed in the legend).
- Hovering a surface shows part, component, armor group, thickness and the primary flag.
- Mouse: drag to rotate, right-drag to pan, wheel to zoom.

`armor-lens [game dir] [vehicle id]` opens the vehicle directly. The window layout is saved in
`armor-lens-layout.ini`, also next to the exe.

### `--check-all`

Opens no window. It parses every vehicle of every nation, decodes all their collision models,
checks every tech tree layout against the vehicle list, and prints a report. The exit code is 0 when everything that exists parsed, 1 otherwise. Run it after
each game patch to see whether the formats changed (about 10 seconds for the whole client).

```
1279 vehicles: 1277 ok, 2 without collision files, 0 failed
6253 collision files, 4370527 triangles decoded
538 tech tree nodes, 0 problems
RESULT: OK
```

Some event and test vehicles ship a definition but no collision files; they are listed as `MISSING`
and don't count as failures. The game folder comes from the argument or from `armor-lens.ini`.

On Windows the app is built as a console program, so terminals wait for it and show the report.
Its manifest asks Windows (11 24H2 and later) not to open a console window when it's started from
Explorer; on older Windows a console that only the app uses is closed at startup.

## Building

- **Windows:** `build.bat` (Visual Studio 2022 C++ build tools and CMake 3.20 or later). It finds
  Visual Studio through vswhere; for a custom setup, put `VCVARS`/`PATH` in a `build.local.bat`.
- **Linux / macOS:** `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build`.
  Linux needs the X11, Xi, Xcursor and OpenGL development packages.

GitHub Actions builds all three platforms on every push (`.github/workflows/build.yml`) and
attaches the binaries to each run. Only the Windows build has been run and checked by hand so far.

## Releases and updates

A release is made by pushing a tag `v<version>` that matches `project(... VERSION ...)` in
`CMakeLists.txt`. `.github/workflows/release.yml` then builds every platform and publishes a GitHub
release with:

- the program for each platform as one file (`armor-lens-windows-x64.exe`, `armor-lens-linux-x64`,
  `armor-lens-macos-arm64`, plus `.tar.gz` copies of the last two that keep the executable bit);
- `SHA512SUMS`, the SHA-512 of every file, and `SHA512SUMS.sig`, its Ed25519 signature.

The signature is made with the private release key, kept outside the repository and given to the
workflow as the `RELEASE_SIGNING_KEY` secret (the PEM file's text). Its public half is
`.github/release-key.pub.pem` and is built into the app (`src/app/updater.cpp`).

In the app, Settings shows the version and checks GitHub for a newer release (on request, and at
startup unless that option is off). Updating downloads this platform's file, checks the signature
of `SHA512SUMS` and the file's SHA-512, and only then puts it in place of the running program
(on Windows the old file is kept as `armor-lens.exe.old` until the next start). The check sends
GitHub a plain HTTPS request with the user agent `armor-lens/<version>` and nothing else.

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
- Check: the decoded triangle count equals `numTriangles` for every body. Tested with `--check-all` on all 1,279 vehicles in the EU client
  (December 2026): 1,277 export; the other 2 ship without any collision files.

## Layout

- `src/pkg.*`: `.pkg` (stored zip) reader and package index
- `src/packed_xml.*`: BigWorld packed XML reader
- `src/havok_tag.*`: generic Havok tagfile reader (types, items, field access by name)
- `src/collision.*`: armor mesh extraction (compressed mesh decoding)
- `src/vehicle.*`: vehicle definitions, module lists and assembling a configuration
- `src/techtree.*`: tech tree layouts; `src/localization.*`: `.mo` text catalogs; `src/gamedir.*`: finding and checking the game folder
- `src/app/`: the app: `app.cpp` (screens, setup, `--check-all`), `tree_view.*` (tech tree),
  `viewer.*` (3D viewer), `textures.*` (PNG icons), `folder_picker.*` (native dialogs),
  `shaders.h` (hand-written shaders for each backend), Windows manifest
- `third_party/`: vendored sokol, Dear ImGui and stb_image, unchanged (versions in `third_party/README.md`)
- `assets/icon/`: the app icon. `armor-lens.svg` is the master artwork (`armor-lens-small.svg` is the
  simplified version for 16-32 px). `render.html` renders both to `png/`, and `tools/make_icons.py`
  packs them into `armor-lens.ico` (embedded in the Windows exe), `armor-lens.icns` (macOS) and
  `src/app/icon_data.h` (the window icon on every platform).
- `research/`: the Python scripts used to reverse-engineer the format (`tagreader.py`, `export.py`, `render.py`, `pxml.py`, ...).
  They read files you extract from the game yourself and write their output locally.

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
