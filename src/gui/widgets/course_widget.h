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

#ifndef OPENORIENTEERING_COURSE_WIDGET_H
#define OPENORIENTEERING_COURSE_WIDGET_H

#include <vector>

#include <QObject>
#include <QString>
#include <QWidget>

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;
class QToolButton;

namespace OpenOrienteering {

class CourseSetting;
class Map;
struct Course;


/**
 * Displays and edits courses and control descriptions.
 */
class CourseWidget : public QWidget
{
Q_OBJECT
public:
	/**
	 * \param tool_actions   Displayed as tool buttons
	 * \param output_actions Displayed in a menu
	 */
	CourseWidget(Map& map, const std::vector<QAction*>& tool_actions, const std::vector<QAction*>& output_actions, QWidget* parent = nullptr);
	~CourseWidget() override;
	
	/** Creates a new course, with a unique name, and displays it. */
	void addCourse();
	
private:
	void update();
	void updateControls();
	void updateView();
	void changeEventName();
	void changeCourse();
	void changeControl(int row, int column);
	void changeSymbolScale();
	void deleteCourse();
	void deleteControls();
	
	/** Returns the displayed course, or nullptr. */
	const Course* currentCourse() const;
	
	Map& map;
	bool updating = false;
	
	QLineEdit* event_edit;
	QComboBox* course_box;
	QToolButton* delete_course_button;
	QWidget* course_panel;
	QLineEdit* name_edit;
	QLineEdit* sequence_edit;
	QSpinBox* climb_edit;
	QLabel* info_label;
	QComboBox* variation_box;
	QComboBox* part_box;
	QTableWidget* controls_table;
	QCheckBox* visible_check;
	QCheckBox* description_check;
	QDoubleSpinBox* symbol_scale_edit;
	
	Q_DISABLE_COPY(CourseWidget)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_WIDGET_H
