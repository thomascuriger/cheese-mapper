# TODO

Planned features, in suggested order. All of them are wanted; the order reflects benefit, effort and dependencies.
Numbers in brackets refer to the gap table in [`doc/feature-inventory.md`](doc/feature-inventory.md),
which has the details, the current state in the code and the OCAD reference.

When a feature is done: tick it here, move it from the gap table to the existing features there,
and add it to [`CHANGELOG.md`](CHANGELOG.md).

## 1. Quick wins

- [x] Legibility check: list all objects below the minimum length or area (#1)
- [x] Mirror objects (#8)
- [x] Background map favourites (#10)
- [x] Backup copy when opening a file (#11)

## 2. Editing and quality

- [x] Move shared borders together (#5)
- [x] Geometry clean-up: overshoots/undershoots, duplicates, self-intersections, invalid objects (#6)
- [x] Move or duplicate parallel (#7)
- [x] Legibility check: gaps between objects (#1)
- [x] Legibility halo while drawing (#9)

## 3. Base data

- [x] Online background maps: save a section of a tile service, WMS or WMTS as template (#2)
- [x] Online background maps: live display which loads tiles while moving the map (#2)
- [x] Terrain model: contours, hillshade, slope (#3)
- [x] Vegetation height from surface and terrain model rasters (#4)
- [x] LiDAR point clouds (LAS/LAZ): cliffs, feature map (#4)

## 4. Output and collaboration

- [x] Layout elements: scale bar, legend, QR code (#13)
- [x] Geospatial PDF (#12)
- [x] Compare two map files by object (#14)
- [x] Merge the changes from a copy of the map (#15)
- [x] Exchange changes with field devices directly, without copying files (#15)

## 5. Course setting

- [x] Several courses with controls and control descriptions (#16)
- [x] Relay variations, map flip/exchange, course statistics (#16)
- [x] Livelox upload (#18). SPORTident Center has no public interface for uploading maps or courses.
- [x] Route analysis (#17)
