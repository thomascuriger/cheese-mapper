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

#ifndef OPENORIENTEERING_COURSE_DIALOGS_H
#define OPENORIENTEERING_COURSE_DIALOGS_H

#include <QDialog>
#include <QObject>

#include "core/courses/course_setting.h"

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QWidget;

namespace OpenOrienteering {


/**
 * Edits the properties of a course.
 */
class CoursePropertiesDialog : public QDialog
{
Q_OBJECT
public:
	/** An index of -1 creates a new course when the dialog is accepted. */
	CoursePropertiesDialog(const CourseSetting& setting, int index, QWidget* parent = nullptr);
	~CoursePropertiesDialog() override;
	
	/** The changed courses */
	const CourseSetting& setting() const { return new_setting; }
	
	/** The index of the edited or new course */
	int index() const { return course_index; }
	
	void accept() override;
	
private:
	CourseSetting new_setting;
	int course_index;
	QLineEdit* name_edit;
	QLineEdit* classes_edit;
	QComboBox* type_box;
	QSpinBox* climb_edit;
	QComboBox* label_box;
	QSpinBox* first_number_edit;
	
	Q_DISABLE_COPY(CoursePropertiesDialog)
};


/**
 * Edits the properties of the event, and creates several courses at once.
 */
class CourseEventDialog : public QDialog
{
Q_OBJECT
public:
	explicit CourseEventDialog(const CourseSetting& setting, QWidget* parent = nullptr);
	~CourseEventDialog() override;
	
	const CourseSetting& setting() const { return new_setting; }
	
	void accept() override;
	
private:
	CourseSetting new_setting;
	QLineEdit* title_edit;
	QSpinBox* code_edit;
	QDoubleSpinBox* symbol_scale_edit;
	QPlainTextEdit* courses_edit;
	
	Q_DISABLE_COPY(CourseEventDialog)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_DIALOGS_H
