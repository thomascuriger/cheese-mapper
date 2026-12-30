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

#ifndef OPENORIENTEERING_POINT_CLOUD_H
#define OPENORIENTEERING_POINT_CLOUD_H

#include <memory>

#include <QtGlobal>
#include <QByteArray>
#include <QRectF>
#include <QString>
#include <QStringList>

#include "gdal/raster_tools.h"

namespace OpenOrienteering {

/**
 * Functions for LiDAR point clouds in LAS and LAZ format.
 * 
 * The points must be classified, i.e. the points on the ground must be known.
 */
namespace PointCloud {

/// Standard classes of the LAS specification
enum Classification : quint8
{
	Ground   = 2,
	Building = 6,
	LowNoise = 7,
	Water    = 9,
	Bridge   = 17,
	HighNoise = 18,
};


struct Point
{
	double x;
	double y;
	double z;
	quint8 classification;
};


/**
 * Reads the points from a file one after the other.
 * 
 * Any name which is supported by GDAL's virtual file systems can be used.
 */
class Reader
{
public:
	Reader();
	Reader(const Reader&) = delete;
	Reader& operator=(const Reader&) = delete;
	~Reader();
	
	/** Opens the file and reads the header. */
	bool open(const QString& path, QString* error);
	
	/**
	 * Reads the next point which is not marked as deleted.
	 * 
	 * Returns false at the end or if there is an error.
	 */
	bool read(Point& point);
	
	/** Returns true if the end of the file was reached unexpectedly. */
	bool hasError() const;
	
	/** The bounding box of the points, with bottom() being the maximum y value. */
	QRectF extent() const;
	
	/** The coordinate reference system, or an empty value if unknown. */
	QByteArray crs() const;
	
	quint64 numPoints() const;
	
	/** The number of points which were read, including deleted ones. */
	quint64 position() const;
	
private:
	struct Private;
	std::unique_ptr<Private> d;
};


/** Returns true if compressed files (LAZ) are supported by this program. */
bool supportsCompression();


/**
 * Replaces ZIP archives by the point clouds they contain.
 */
QStringList expandArchives(const QStringList& paths);


struct Options
{
	double cell_size = 1;           ///< The size of a pixel, in units of the coordinate system
	double cliff_angle = 50;        ///< The minimum slope of cliffs, in degrees
	double cliff_height = 1;        ///< The minimum height of cliffs, in meters
	double undergrowth_min = 0.4;   ///< The minimum height of undergrowth, in meters
	double undergrowth_max = 2.5;   ///< The maximum height of undergrowth, in meters
	double max_height = 25;         ///< The height of vegetation which is displayed by the darkest color
	QString default_crs;            ///< This is used when a file doesn't define its CRS.
};

/// The files to be created. Empty names are skipped.
struct Output
{
	QString terrain_path;     ///< A terrain model, i.e. the elevation of the ground
	QString height_path;      ///< An image of the height of vegetation and buildings
	QString feature_path;     ///< An image with cliffs, dense vegetation, open land, buildings, and water
};

/// The colors of the feature image
namespace FeatureColor {
constexpr quint32 cliff      = 0x000000;
constexpr quint32 building   = 0x969696;
constexpr quint32 water      = 0x00a0ff;
constexpr quint32 open_land  = 0xffdc78;
constexpr quint32 forest     = 0xffffff;
constexpr quint32 dense[3]   = { 0xc8ffb4, 0x8cf064, 0x28c814 };
}


/**
 * Creates terrain model and images from point clouds.
 * 
 * All files must use the same coordinate reference system.
 */
bool process(const QStringList& paths, const Options& options, const Output& output, const RasterTools::ProgressFunction& progress, QString* error);


}  // namespace PointCloud

}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_POINT_CLOUD_H
