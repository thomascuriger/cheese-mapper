# Changelog

Changes of Cheese Mapper compared with the upstream project, OpenOrienteering Mapper.
The newest changes are at the top. Planned features are in [`TODO.md`](TODO.md).

## Unreleased

### Changed

- The program is called **Cheese Mapper**. Settings and maps of OpenOrienteering Mapper continue to work.

### Added

**Course setting** (Courses menu)

- **Course bar** above the map, with the tools and a tab for "All controls" and for each course. It is only displayed
  when the map has got controls or courses. Start with Courses > New course setting, and enter the names of the courses.
- **Controls and courses**: any number of courses for the same set of controls, stored in the map file.
  Start, controls and finish are placed by clicking, and moved by dragging. New controls follow the selected control,
  or are inserted into the selected or nearest leg. Controls of other courses are displayed in pale purple, and added by clicking.
  Removing a control from a course keeps it for other courses. All changes can be undone.
- Courses can be duplicated, reordered and renamed. They have got classes, climb, a type (given order or score),
  and labels with number, code or both.
- Legs can be bent and numbers can be moved by dragging. Out-of-bounds areas, crossing points, refreshments and other
  symbols are drawn for one course or for all courses.
- **Control descriptions** with the IOF symbols, edited in a table like the printed one, and placed on the map for each course.
  They can also be printed separately or saved as PDF file, with several copies on each page, for each course and for all controls.
- **Forks and loops**: `S1 (31 | 32) 33 [34 35 33 | 36 37 33] F1`. Relay teams get balanced variations, as a table and CSV file.
- **Map exchange and map flip**: `31 /`. Each part of the map can be displayed and printed separately.
- **Output**: a PDF file for each course, variation and part of the map; IOF XML 3.0 including variations and relay teams;
  statistics with length, climb, and the use of the controls, also as CSV file.
- **Route analysis**: finds the fastest routes and alternatives for each leg, with length, climb and time. The runnability is taken
  from the symbols (ISOM, ISSprOM, and their previous versions), the climb from an optional terrain model. The times are estimates.
- **Send to Livelox**: creates an event from the map and the courses. The direct upload needs a client ID, which Livelox assigns
  on request. Without it, the files can be saved for uploading them on the website.

**Quality**

- **Check map** (Edit menu): lists objects below the minimum length or area of their symbol, gaps which are too small,
  duplicates, crossing area boundaries, invalid objects, and line ends which stop just before or just behind another line.
  Selecting an entry shows the object. "Fix all" deletes duplicate and invalid objects and connects line ends.
- **Legibility halo** (View menu): shows the minimum gap around the line or area while drawing.

**Editing**

- **Mirror** objects horizontally and vertically (Tools menu).
- **Move parallel** (Tools menu): moves or duplicates lines and areas by a given distance.
- **Move shared borders** (Tools menu): with this option, the edit tools also move the points of other objects at the same position.

**Background maps**

- **Load online map** (Templates menu): saves a section of a tile service, WMS or other GDAL source (e.g. WMTS) as a
  georeferenced image and opens it as a template. It is available offline afterwards.
  Alternatively, the live display loads the visible section while moving the map. Includes aerial images and hillshade of swisstopo.
- **Terrain model** (Templates menu): creates contour lines, a hillshade image, and a slope image from an elevation raster.
  Together with a surface model raster, it creates an image of the vegetation height.
- **LiDAR point cloud** (Templates menu): reads classified LAS files, also from ZIP archives as provided by swisstopo, and
  LAZ files if the program is built with LASzip. It creates an image with cliffs, dense vegetation in three levels, open land,
  buildings and water, an image of the vegetation height, and a terrain model for contour lines and hillshade.
- **Favourites**: mark templates as favourites (Edit menu of the template window), and switch through them by a shortcut (View menu).

**Layout and output**

- **Insert layout element** (Map menu): scale bar, legend of the symbols in use, and QR code.
- **Geospatial PDF**: the PDF export can add georeferencing to maps on a single page. This needs GDAL with PDF support.

**Working with files**

- **Compare with another map** (File menu): lists added, deleted and changed objects, and takes over selected ones.
- **Merge changes** (File menu): takes over the changes from a copy of the map, e.g. from field work.
  Objects which were changed in both versions are listed as conflicts.
- **Exchange with mobile devices** (File menu): a phone or tablet in the same network scans a QR code, downloads the map,
  and sends it back after the field work. The changes are merged, even if the map on the computer was changed in the meantime.
- **Backup copy** when opening a file, as `<file name>.bak` (option in the general settings, off by default).

### Fixed

- The main window opens on a connected screen, and fits into it, when a monitor was removed.
