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

#ifndef OPENORIENTEERING_MAP_COURSE_FEATURE_H
#define OPENORIENTEERING_MAP_COURSE_FEATURE_H

#include <functional>
#include <vector>

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include "tools/course_tool.h"

class QAction;
class QDockWidget;
class QMenu;
class QTreeWidget;

namespace OpenOrienteering {

class CourseWidget;
class Map;
class MapEditorController;
class MapView;

/**
 * Provides the user interface for course setting.
 */
class MapCourseFeature : public QObject
{
	Q_OBJECT
public:
	MapCourseFeature(MapEditorController& controller);
	
	~MapCourseFeature() override;
	
	/** Adds the actions to the given menu. */
	void addActions(QMenu& menu);
	
	/** Creates the dock widget if needed. */
	CourseWidget* courseWidget();
	
	/**
	 * Creates a PDF file for each course, variation, and part of the map.
	 * 
	 * Uses the settings for printing. Existing files are replaced.
	 * The progress function gets values from 0 to 1, and returns false in order
	 * to cancel the operation.
	 * Returns the created files. If there is an error, sets the error text.
	 */
	static QStringList exportPdfs(Map& map, const MapView* view, const QString& directory, const std::function<bool (double)>& progress, QString* error);
	
	/** Returns true if elements of any course are outside of the print area. */
	static bool exceedsPrintArea(Map& map);
	
	/** Returns the items of the table as text with semicolons. */
	static QByteArray tableToCsv(const QTreeWidget& table);
	
	/** The names of the files which will be created by exportPdfs(). */
	static QStringList pdfNames(const Map& map);
	
private:
	void showWindow(bool visible);
	
	void setTool(CourseTool::Mode mode, QAction* action);
	
	/** Displays the errors which prevent any output. */
	bool checkCourses();
	
	void exportIofXml();
	
	void exportPdfFiles();
	
	void showStatistics();
	
	void showRelayTeams();
	
	MapEditorController& controller;
	QPointer<QDockWidget> dock_widget;      // child of the controller's window
	QPointer<CourseWidget> course_widget;   // child of dock_widget
	QAction* window_action;                 // child of this
	std::vector<QAction*> tool_actions;     // children of this
	std::vector<QAction*> output_actions;   // children of this
	
	Q_DISABLE_COPY(MapCourseFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_COURSE_FEATURE_H
