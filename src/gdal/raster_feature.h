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

#ifndef OPENORIENTEERING_RASTER_FEATURE_H
#define OPENORIENTEERING_RASTER_FEATURE_H

#include <functional>

#include <QObject>
#include <QString>

#include "gdal/raster_tools.h"

class QAction;
class QRectF;

namespace OpenOrienteering {

class Georeferencing;
class MapEditorController;

/**
 * Provides the user interface for online maps and terrain models.
 * 
 * Online maps are saved as local images. So they are available without an
 * internet connection, too, for example for field work.
 */
class RasterFeature : public QObject
{
	Q_OBJECT
public:
	RasterFeature(MapEditorController& controller);
	
	~RasterFeature() override;
	
	QAction* onlineMapAction() { return online_map_action; }
	
	QAction* terrainAction() { return terrain_action; }
	
	QAction* pointCloudAction() { return point_cloud_action; }
	
	/** Returns the bounding box in projected coordinates. */
	static QRectF projectedExtent(const Georeferencing& georef, const QRectF& map_extent);
	
	/** 
	 * Adds the contour lines to the map, and selects them.
	 * 
	 * Returns the number of new objects.
	 */
	static int addContours(MapEditorController& controller, const QString& dem_path, const RasterTools::ContourOptions& options, const RasterTools::ProgressFunction& progress, QString* error);
	
private:
	void showOnlineMapDialog();
	
	void openTerrainModel();
	
	void showTerrainDialog(const QString& dem_path);
	
	void showPointCloudDialog();
	
	bool ensureGeoreferenced();
	
	QString outputPath(const QString& suffix);
	
	QString outputPath(const QString& suffix, const QString& extension, const QString& title, const QString& filter);
	
	/** Runs the function with a progress dialog, and displays errors. */
	bool run(const QString& label, const std::function<bool (const RasterTools::ProgressFunction&, QString*)>& function);
	
	void addTemplate(const QString& path);
	
	MapEditorController& controller;
	QAction* online_map_action;  // child of this
	QAction* terrain_action;     // child of this
	QAction* point_cloud_action; // child of this
	
	Q_DISABLE_COPY(RasterFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_RASTER_FEATURE_H
