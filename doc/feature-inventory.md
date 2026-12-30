# Feature inventory and OCAD gap analysis

What CheeseMapper can do, where the code lives, and which useful OCAD functions it lacks.
Update the matching row when a feature is added, changed or removed.

State: 2026-12-30, from reading the code (menu actions, tools, file formats), not from testing every function.

## Existing features

| Area | Features | Code |
|---|---|---|
| Drawing | Points, paths (straight and Bezier), circles/ellipses, rectangles, freehand, fill bounded area, text; snapping, following existing objects, fixed angles, azimuth/length display | `src/tools/draw_*`, `fill_tool`, `tool_helpers` |
| Editing | Edit points and lines, rotate, scale, rotate pattern, duplicate, switch symbol, fill/create border, switch dash direction, connect paths, cut objects and holes, clip/erase area, distribute points along path | `src/tools/`, `src/gui/map/map_editor.cpp` |
| Geometry | Union, intersection, difference, XOR, merge holes, convert to curves, simplify, measure length and area | `src/core/objects/boolean_tool.cpp`, `src/gui/widgets/measure_widget.cpp` |
| Finding | Search in symbol names, tags and text; query language; select by symbol | `src/core/objects/object_query.cpp`, `src/gui/map/map_find_feature.cpp` |
| Map structure | Map parts, object tags, notes, map information, undo/redo saved in the file, autosave | `src/core/`, `src/undo/` |
| Symbols and colours | Point, line, area, text and combined symbols; hide/protect; replace symbol set; CRT files; spot colours, CMYK, knockout | `src/core/symbols/`, `src/gui/symbols/` |
| Symbol sets | ISOM 2017-2, ISSprOM 2019, ISMTBOM, ISSkiOM 2019, ISInOM 2027, Course Design (includes control description symbols) | `symbol sets/` |
| Georeferencing | CRS selection through PROJ, declination/grivation, grid, map scaling and rotation | `src/core/georeferencing.cpp`, `src/gui/georeferencing_dialog.cpp` |
| Templates | Images, georeferenced rasters, maps, GPX and vector data; adjustment with pass points; painting on templates; line vectorisation (cove) | `src/templates/`, `src/gdal/`, `3rd-party/cove` |
| Import | `.omap`/`.xmap`, OCD, vector formats enabled in GDAL/OGR (Shape, OSM, DXF, GeoPackage, ...) | `src/fileformats/`, `src/gdal/ogr_file_format.cpp` |
| Export | OCD 8 to 12, vector data through OGR, PDF, images with world file, KMZ/KML | `src/fileformats/`, `src/gdal/`, `src/gui/print_widget.cpp` |
| Courses | One simple course, from a single path object, as IOF XML 3.0 or KML | `src/fileformats/*course_export.cpp` |
| Printing | Vector, raster, colour separations, overprint simulation, different scale, custom area | `src/core/map_printer.cpp` |
| Field work | Android app, GPS display and track recording, GPS points and temporary markers, compass, align map with north | `src/sensors/`, `src/android/` |

## Useful OCAD features that are missing

Benefit and effort are estimates. "Since" is the OCAD release note or blog post that announced it;
"n/a" means OCAD lists the feature without a date.

| # | Feature | OCAD since | Benefit | Effort | State here |
|---|---|---|---|---|---|
| 1 | Legibility check: list all objects below the minimum size, later also gaps | 2019, 2022 | high | small for sizes, large for gaps | Symbols store minimum length/area. `PathObject::isAreaTooSmall()` and `isLineTooShort()` exist but nothing calls them. Only the measure widget warns, for one object at a time |
| 2 | Online background maps (WMS/WMTS, aerial images) | 2020 | high | medium to large | No UI. `GdalTemplate` reads the whole raster into memory, so tiled, asynchronous loading is needed |
| 3 | Terrain model: contours, hillshade, slope | before 2018, improved 2018, 2021 and 2026 | high | medium with a ready DEM | None. `GdalImageReader` reads only 8-bit rasters, so elevation rasters cannot be shown. GDAL already offers contour and DEM processing |
| 4 | LiDAR point clouds (LAS/LAZ): vegetation height, cliffs, feature map | 2018, 2024, 2026 | high | large | None. Needs a point cloud library such as PDAL |
| 5 | Move shared borders together (congruent vertices, neighbouring segments) | 2018 | high | medium | None. `ObjectMover` can already move points of several objects; finding the congruent ones is missing |
| 6 | Geometry clean-up: overshoots/undershoots, duplicates, self-intersections, invalid objects | 2018, partly n/a | medium to high | medium | None |
| 7 | Move or duplicate parallel | 2019 | medium | medium | None |
| 8 | Mirror objects | n/a | medium | small | None |
| 9 | Legibility halo while drawing | 2021 | medium | medium | None. Fits together with 1 |
| 10 | Background map favourites | 2024 | medium | small | Templates can only be shown one by one or hidden all at once |
| 11 | Backup copy when opening a file | 2019 | medium | small | Autosave only covers crash recovery |
| 12 | Geospatial PDF | 2020 | medium | medium | None |
| 13 | Layout elements: scale bar, legend, QR code | 2022 for QR code | medium | medium | Must be drawn by hand |
| 14 | Compare two map files by object | 2023 or earlier | medium | medium to large | None |
| 15 | Exchange and merge changes between field devices and desktop | 2025, 2026 | medium to high for teams | large | Files are copied by hand |
| 16 | Full course setting: several courses, control descriptions, relay variations, map flip/exchange, statistics | before 2018, extended to 2026 | high for course setters | very large | One simple course only |
| 17 | Route analysis | 2019, 2023 | low for mapping | very large | None. Depends on 3 and 16 |
| 18 | Livelox and SPORTident Center upload | 2020, 2021 | low to medium | medium | None. Needs access to the services' interfaces |

Suggested order: 1, 8, 10 and 11 as quick wins, then 5 and 6, then 2 and 3. Item 4 builds on 3.

## OCAD sources

- [Release notes 20.8.2 to 20.8.7 (2026)](https://dwn.ocad.com/OCAD2018/OCAD_2018_Update.txt)
- [Blog](https://web.ocad.com/blog/), with yearly reviews for
  [2021](https://web.ocad.com/blog/2022/01/review-of-ocad-development-in-2021/),
  [2023](https://web.ocad.com/blog/2024/01/review-of-ocad-development-2023/),
  [2024](https://web.ocad.com/blog/2025/01/review-of-ocad-development-2024/) and
  [2025](https://web.ocad.com/blog/2026/01/review-of-ocad-development-2025/)
- [Feature overview](https://web.ocad.com/feature-overview)

The detailed release notes for 2018 to 2025 were not accessible. Those years rely on the blog, so small
improvements may be missing.
