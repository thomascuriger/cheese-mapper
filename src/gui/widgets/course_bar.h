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

#ifndef OPENORIENTEERING_COURSE_BAR_H
#define OPENORIENTEERING_COURSE_BAR_H

#include <vector>

#include <QObject>
#include <QWidget>

class QAction;
class QPoint;
class QTabBar;

namespace OpenOrienteering {

class Map;


/**
 * Displays the tools for course setting, and a tab for each course.
 * 
 * The bar is only visible when the map has got controls or courses.
 */
class CourseBar : public QWidget
{
Q_OBJECT
public:
	/** A nullptr in the list of tools is a separator. */
	CourseBar(Map& map, const std::vector<QAction*>& tool_actions, QAction* add_course_action, const std::vector<QAction*>& course_actions, QWidget* parent = nullptr);
	~CourseBar() override;
	
	QTabBar* tabBar() { return tabs; }
	
signals:
	void courseActivated();
	
private:
	void update();
	void selectCourse(int index);
	void showContextMenu(const QPoint& position);
	
	Map& map;
	std::vector<QAction*> course_actions;
	QTabBar* tabs;
	bool updating = false;
	
	Q_DISABLE_COPY(CourseBar)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_BAR_H
