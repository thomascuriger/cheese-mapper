/*
 *    Copyright 2026 Thomas Curiger
 *
 *    This file is part of OpenOrienteering.
 *
 *    OpenOrienteering is free software: you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation, either version 3 of the License, or
 *    (at your option) any later version.
 *
 *    OpenOrienteering is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with OpenOrienteering.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef OPENORIENTEERING_RASTER_TOOLS_H
#define OPENORIENTEERING_RASTER_TOOLS_H

#include <functional>
#include <memory>
#include <vector>

#include <QtGlobal>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QString>

class QTransform;

namespace OpenOrienteering {

class Georeferencing;
class PathObject;
class Symbol;


/**
 * Functions for terrain models and online maps.
 * 
 * All functions report errors by the ErrorString parameter, which must not be
 * nullptr. The progress function gets values from 0 to 1. It returns false in
 * order to cancel the operation.
 */
namespace RasterTools {

using ProgressFunction = std::function<bool (double)>;


struct ContourOptions
{
	double interval   = 5;      ///< The vertical distance of the contour lines.
	int index_every   = 5;      ///< Every n-th contour line is an index contour. 0 disables index contours.
	int smoothing     = 2;      ///< The number of smoothing passes for the terrain model.
	double min_length = 1.5;    ///< The minimum length of contour lines, in mm on the map.
	double tolerance  = 0.05;   ///< The tolerance for removing points, in mm on the map.
	bool curves       = true;   ///< Create curves instead of polygonal lines.
	const Symbol* symbol       = nullptr;
	const Symbol* index_symbol = nullptr;  ///< If this is nullptr, symbol is used.
};


/**
 * Creates contour lines from a terrain model.
 * 
 * The map must be georeferenced. The terrain model may use another coordinate
 * reference system. If it doesn't define one, it is assumed to be the map's.
 * The elevation is stored in the tag "ele".
 */
std::vector<std::unique_ptr<PathObject>> createContours(
        const QString& dem_path,
        const Georeferencing& georef,
        const ContourOptions& options,
        const ProgressFunction& progress,
        QString* error );


/**
 * Returns the elevation for the cells of a raster, line by line.
 * 
 * The extent is given in map coordinates. The y axis points down.
 * The value is NaN where the elevation is unknown.
 */
std::vector<float> sampleElevations(
        const QString& dem_path,
        const Georeferencing& georef,
        const QRectF& map_extent,
        const QSize& size,
        QString* error );


/** Creates a shaded relief image from a terrain model. */
bool createHillshade(const QString& dem_path, const QString& output_path, const ProgressFunction& progress, QString* error);


/**
 * Creates an image of the slope from a terrain model.
 * 
 * Flat areas are white. Areas of max_angle (in degrees) and above are black.
 */
bool createSlopeImage(const QString& dem_path, const QString& output_path, double max_angle, const ProgressFunction& progress, QString* error);


/**
 * Creates an image of the height of vegetation and buildings.
 * 
 * This is the difference of a surface model and a terrain model. The terrain
 * model is adjusted to the grid of the surface model.
 * The ground is white. The color gets darker up to max_height (in meters).
 */
bool createHeightImage(const QString& surface_path, const QString& terrain_path, const QString& output_path, double max_height, const ProgressFunction& progress, QString* error);


/**
 * Returns a GDAL source for tiles in the Web Mercator projection.
 * 
 * The URL must contain the placeholders {z}, {x} and {y}.
 */
QString tileSource(const QString& url_template, int max_zoom);

/** Returns a GDAL source for the given layers of a Web Map Service. */
QString wmsSource(const QString& url, const QString& layers, const QString& image_format);


/**
 * Saves a section of a raster source as a georeferenced image.
 * 
 * The source may be a file, or the result of tileSource() or wmsSource(), or
 * any other name which is supported by GDAL, e.g. "WMTS:https://...".
 * 
 * \param extent The section, in projected coordinates of the given CRS.
 * \param resolution The size of a pixel, in units of the CRS.
 */
bool saveRasterSection(
        const QString& source,
        const QString& output_path,
        const QRectF& extent,
        const QString& crs_spec,
        double resolution,
        const ProgressFunction& progress,
        QString* error );

/**
 * Adds georeferencing to a PDF file with a single page.
 * 
 * \param paper_size The size of the page, in mm
 * \param paper_to_map The transformation from the position on the page (in mm,
 *        from the top left corner) to map coordinates
 */
bool georeferencePdf(const QString& path, const QSizeF& paper_size, const QTransform& paper_to_map, const Georeferencing& georef, QString* error);


/** The maximum number of pixels which is supported by saveRasterSection(). */
constexpr qint64 max_pixels = 100000000;


}  // namespace RasterTools

}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_RASTER_TOOLS_H
