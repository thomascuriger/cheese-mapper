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
class QVBoxLayout;

namespace OpenOrienteering {

class CourseBar;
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
	
	/**
	 * Adds the bar with the tools and the courses to the layout of the map window.
	 * 
	 * The bar and the control description are displayed only when the map has
	 * got controls or courses.
	 */
	void addCourseBar(QVBoxLayout& layout);
	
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
	
	void setTool(CourseTool::Mode mode, QAction* action, const QString& symbol = {});
	
	/** Activates the next tool after placing an element. */
	void nextTool(int mode);
	
	void createSpecialActions();
	
	/** Updates the state of actions, and shows or hides the windows. */
	void updateState();
	
	/** Returns the index of the displayed course, or -1. */
	int currentCourse() const;
	
	/** Changes the courses, and displays the given course. */
	void changeCourses(const CourseSetting& setting, int course);
	
	void editEvent();
	void addCourse();
	void editCourse();
	void duplicateCourse();
	void deleteCourse();
	void moveCourse(int offset);
	void toggleExchange();
	void deleteSelected();
	void deleteUnusedControls();
	
	/** Displays the errors which prevent any output. */
	bool checkCourses();
	
	void exportIofXml();
	
	void printDescriptions();
	
	void exportPdfFiles();
	
	void showStatistics();
	
	void showRelayTeams();
	
	MapEditorController& controller;
	QPointer<QDockWidget> dock_widget;      // child of the controller's window
	QPointer<CourseWidget> course_widget;   // child of dock_widget
	QPointer<CourseBar> course_bar;         // child of the central widget
	QAction* window_action;                 // child of this
	QAction* event_action;                  // child of this
	QAction* add_action;                    // child of this
	std::vector<QAction*> course_actions;   // children of this
	std::vector<QAction*> tool_actions;     // children of this
	QMenu* special_menu;                    // deleted by this
	QAction* exchange_action;               // child of this
	QAction* delete_action;                 // child of this
	QAction* unused_action;                 // child of this
	bool active = false;                    // The map has got controls or courses.
	std::vector<QAction*> output_actions;   // children of this
	
	Q_DISABLE_COPY(MapCourseFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_COURSE_FEATURE_H
