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

#include <QHash>
#include <QIcon>
#include <QObject>
#include <QString>
#include <QWidget>

#include "core/courses/course_setting.h"

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPoint;
class QTableWidget;
class QTableWidgetItem;

namespace OpenOrienteering {

class Map;


/**
 * Displays and edits the control description of the displayed course.
 * 
 * The first click selects a control. Clicking a box of the selected control
 * opens the list of symbols.
 */
class CourseWidget : public QWidget
{
Q_OBJECT
public:
	/**
	 * \param control_actions Displayed in the context menu of the controls
	 * \param output_actions  Displayed in a menu
	 */
	CourseWidget(Map& map, const std::vector<QAction*>& control_actions, const std::vector<QAction*>& output_actions, QWidget* parent = nullptr);
	~CourseWidget() override;
	
	/** Changes a column (C to H, i.e. 0 to 5) of the control description. */
	void setDescription(const QString& code, int column, const QString& value);
	
private:
	/// The meaning of a row of the table
	struct Row
	{
		enum Type { Title, Classes, Name, Control };
		Type type;
		QString code;    ///< for controls
		int index;       ///< The index of the item in the course, or of the control
	};
	
	void update();
	void updateTable();
	void updateView();
	void changeSequence();
	void cellClicked(int row, int column);
	void cellChanged(int row, int column);
	void showContextMenu(const QPoint& position);
	void showSymbols(int row, int column);
	QTableWidgetItem* setCell(int row, int column, const QString& text, bool bold = false, bool editable = false);
	const QIcon& symbolIcon(const QString& number);
	
	/** Returns the displayed course, or nullptr. */
	const Course* currentCourse() const;
	
	Map& map;
	bool updating = false;
	int active_row = -1;
	std::vector<Row> rows;
	QHash<QString, QIcon> icons;
	std::vector<QAction*> control_actions;
	
	QTableWidget* table;
	QLabel* info_label;
	QWidget* course_panel;
	QLineEdit* sequence_edit;
	QLabel* variation_label;
	QComboBox* variation_box;
	QLabel* part_label;
	QComboBox* part_box;
	QCheckBox* visible_check;
	QCheckBox* description_check;
	
	Q_DISABLE_COPY(CourseWidget)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_WIDGET_H
