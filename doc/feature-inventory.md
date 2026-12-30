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
| Editing, continued | Mirror, move or duplicate parallel, move shared borders together | `src/core/objects/object_geometry.cpp`, `object_mover.cpp` |
| Quality | Check for minimum sizes, gaps, duplicates, self-intersections, invalid objects, undershoots and overshoots; legibility halo while drawing | `src/core/objects/object_checks.cpp`, `src/gui/map/map_check_feature.cpp`, `src/tools/draw_line_and_area_tool.cpp` |
| Layout | Scale bar, legend, QR code | `src/core/objects/layout_elements.cpp`, `src/util/qr_code.cpp`, `src/gui/map/map_layout_feature.cpp` |
| Versions | Compare two maps, merge the changes from a copy, backup copy when opening | `src/core/map_diff.cpp`, `src/gui/map/map_compare_feature.cpp`, `src/core/file_backup.cpp` |
| Terrain and online maps | Contours, hillshade, slope from elevation rasters; tile services, WMS, WMTS as live display or saved section | `src/gdal/raster_tools.cpp`, `src/gdal/raster_feature.cpp`, `src/gdal/online_template.cpp` |
| Finding | Search in symbol names, tags and text; query language; select by symbol | `src/core/objects/object_query.cpp`, `src/gui/map/map_find_feature.cpp` |
| Map structure | Map parts, object tags, notes, map information, undo/redo saved in the file, autosave | `src/core/`, `src/undo/` |
| Symbols and colours | Point, line, area, text and combined symbols; hide/protect; replace symbol set; CRT files; spot colours, CMYK, knockout | `src/core/symbols/`, `src/gui/symbols/` |
| Symbol sets | ISOM 2017-2, ISSprOM 2019, ISMTBOM, ISSkiOM 2019, ISInOM 2027, Course Design (includes control description symbols) | `symbol sets/` |
| Georeferencing | CRS selection through PROJ, declination/grivation, grid, map scaling and rotation | `src/core/georeferencing.cpp`, `src/gui/georeferencing_dialog.cpp` |
| Templates | Images, georeferenced rasters, maps, GPX and vector data; adjustment with pass points; favourites; painting on templates; line vectorisation (cove) | `src/templates/`, `src/gdal/`, `3rd-party/cove` |
| Import | `.omap`/`.xmap`, OCD, vector formats enabled in GDAL/OGR (Shape, OSM, DXF, GeoPackage, ...) | `src/fileformats/`, `src/gdal/ogr_file_format.cpp` |
| Export | OCD 8 to 12, vector data through OGR, PDF (optionally geospatial), images with world file, KMZ/KML | `src/fileformats/`, `src/gdal/`, `src/gui/print_widget.cpp` |
| LiDAR point clouds | LAS, zipped LAS, LAZ (optional, LASzip): image of cliffs, vegetation density, open land and buildings; vegetation height; terrain model | `src/gdal/point_cloud.cpp`, `src/gdal/raster_feature.cpp` |
| Course setting | Several courses with a tab for each, score courses, bent legs, overprint symbols for each course, control descriptions (on the map, printed separately, PDF), forks and loops, relay teams, map exchange, statistics, PDF for each course, IOF XML 3.0 | `src/core/courses/`, `src/tools/course_tool.cpp`, `src/gui/map/map_course_feature.cpp`, `src/gui/course_dialogs.cpp`, `src/gui/course_description_dialog.cpp`, `src/gui/widgets/course_{bar,widget}.cpp`, `src/fileformats/course_data_export.cpp` |
| Courses | One simple course, from a single path object, as IOF XML 3.0 or KML | `src/fileformats/*course_export.cpp` |
| Printing | Vector, raster, colour separations, overprint simulation, different scale, custom area | `src/core/map_printer.cpp` |
| Route analysis | Fastest routes and alternatives for each leg, from ISOM/ISSprOM symbols and an optional terrain model | `src/core/courses/route_finder.cpp`, `src/gui/map/map_route_feature.cpp` |
| Livelox | Upload of map and courses (needs a client ID from Livelox), or saving the files | `src/fileformats/livelox_client.cpp`, `src/gui/map/map_livelox_feature.cpp` |
| Exchange with mobile devices | Web server in the local network with QR code; merges the returned map | `src/util/share_server.cpp`, `src/gui/map/map_share_feature.cpp` |
| Field work | Android app, GPS display and track recording, GPS points and temporary markers, compass, align map with north | `src/sensors/`, `src/android/` |

## Useful OCAD features that are missing

All features which were selected from the comparison with OCAD exist now; see [`TODO.md`](../TODO.md).

Not possible at the moment: uploading maps or courses to SPORTident Center. Its public
[interface](https://docs.sportident.com/developers/center-rest-api) only provides data for reading.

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
