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

#ifndef OPENORIENTEERING_MAP_ROUTE_FEATURE_H
#define OPENORIENTEERING_MAP_ROUTE_FEATURE_H

#include <functional>
#include <vector>

#include <QtGlobal>
#include <QObject>
#include <QPointer>
#include <QString>

#include "core/courses/route_finder.h"

class QAction;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;

namespace OpenOrienteering {

class Map;
class MapEditorController;


/**
 * Provides the user interface for the analysis of routes.
 */
class MapRouteFeature : public QObject
{
	Q_OBJECT
public:
	/// The routes between two controls
	struct Leg
	{
		QString name;
		MapCoordF from;
		MapCoordF to;
		std::vector<Route> routes;  ///< The fastest route is first.
	};
	
	MapRouteFeature(MapEditorController& controller);
	
	~MapRouteFeature() override;
	
	QAction* showAction() { return show_action; }
	
	/**
	 * Finds the routes for the displayed course.
	 * 
	 * The terrain model is optional.
	 * The progress function gets values from 0 to 1, and returns false in order
	 * to cancel the operation.
	 */
	static std::vector<Leg> analyze(const Map& map, const RouteOptions& options, const QString& terrain_path,
	                                const std::function<bool (double)>& progress, QString* error);
	
	/** Displays the routes on the map. Nothing is saved in the map. */
	static void displayRoutes(Map& map, const std::vector<Leg>& legs);
	
	static QString formatTime(double seconds);
	
private:
	void showDialog();
	
	void selectTerrainModel();
	
	void calculate();
	
	void showLeg();
	
	void saveCsv();
	
	MapEditorController& controller;
	std::vector<Leg> legs;
	QAction* show_action;                   // child of this
	QPointer<QDialog> dialog;               // child of the controller's window
	QDoubleSpinBox* pace_edit = nullptr;    // child of dialog
	QDoubleSpinBox* climb_edit = nullptr;   // child of dialog
	QSpinBox* routes_edit = nullptr;        // child of dialog
	QLineEdit* terrain_edit = nullptr;      // child of dialog
	QTreeWidget* list = nullptr;            // child of dialog
	QLabel* summary = nullptr;              // child of dialog
	QPushButton* save_button = nullptr;     // child of dialog
	
	Q_DISABLE_COPY(MapRouteFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_ROUTE_FEATURE_H
