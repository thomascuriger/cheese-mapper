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

#include "course_dialogs.h"

#include <cstddef>

#include <Qt>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLatin1Char>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QVBoxLayout>

#include "gui/util_gui.h"


namespace OpenOrienteering {

namespace {

void addButtons(QDialog* dialog, QFormLayout* form)
{
	auto* button_box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	QObject::connect(button_box, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
	QObject::connect(button_box, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
	auto* layout = new QVBoxLayout(dialog);
	layout->addLayout(form);
	layout->addWidget(button_box);
}

}  // namespace


CoursePropertiesDialog::CoursePropertiesDialog(const CourseSetting& setting, int index, QWidget* parent)
: QDialog(parent)
, new_setting(setting)
, course_index(index)
{
	auto const is_new = index < 0 || std::size_t(index) >= setting.courses.size();
	setWindowTitle(is_new ? tr("Add course") : tr("Course properties"));
	Course course;
	if (is_new)
		course.name = setting.uniqueCourseName(tr("Course %1").arg(setting.courses.size() + 1));
	else
		course = setting.courses[std::size_t(index)];
	
	name_edit = new QLineEdit(course.name);
	name_edit->selectAll();
	classes_edit = new QLineEdit(course.classes);
	classes_edit->setPlaceholderText(tr("e.g. H21, H35"));
	type_box = new QComboBox();
	type_box->addItems({ tr("Controls in the given order"), tr("Score: any order") });
	type_box->setCurrentIndex(course.score ? 1 : 0);
	climb_edit = Util::SpinBox::create(0, 9999, tr("m", "meters"), 5);
	climb_edit->setValue(course.climb);
	label_box = new QComboBox();
	label_box->addItems({ tr("Number"), tr("Code"), tr("Number and code") });
	label_box->setCurrentIndex(int(course.label));
	first_number_edit = new QSpinBox();
	first_number_edit->setRange(1, 999);
	first_number_edit->setValue(course.first_number);
	auto const update_type = [this](int type) {
		label_box->setEnabled(type == 0);
		first_number_edit->setEnabled(type == 0);
	};
	connect(type_box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, update_type);
	update_type(type_box->currentIndex());
	
	auto* form = new QFormLayout();
	form->addRow(tr("Name:"), name_edit);
	form->addRow(tr("Classes:"), classes_edit);
	form->addRow(tr("Type:"), type_box);
	form->addRow(tr("Climb:"), climb_edit);
	form->addRow(tr("Labels of the controls:"), label_box);
	form->addRow(tr("Number of the first control:"), first_number_edit);
	addButtons(this, form);
}

CoursePropertiesDialog::~CoursePropertiesDialog() = default;


void CoursePropertiesDialog::accept()
{
	auto setting = new_setting;
	auto index = course_index;
	auto const name = name_edit->text().trimmed();
	if (index < 0 || std::size_t(index) >= setting.courses.size())
	{
		if (!name.isEmpty() && setting.uniqueCourseName(name) == name)
		{
			Course course;
			course.name = name;
			index = int(setting.addCourse(course));
		}
	}
	else if (!setting.renameCourse(std::size_t(index), name))
	{
		index = -1;
	}
	if (index < 0)
	{
		QMessageBox::warning(this, windowTitle(), tr("Each course needs a different name."));
		name_edit->setFocus();
		return;
	}
	
	auto& course = setting.courses[std::size_t(index)];
	course.classes = classes_edit->text().trimmed();
	course.score = type_box->currentIndex() == 1;
	course.climb = climb_edit->value();
	course.label = Course::Label(label_box->currentIndex());
	course.first_number = first_number_edit->value();
	new_setting = setting;
	course_index = index;
	QDialog::accept();
}



CourseEventDialog::CourseEventDialog(const CourseSetting& setting, QWidget* parent)
: QDialog(parent)
, new_setting(setting)
{
	setWindowTitle(setting.empty() ? tr("New course setting") : tr("Event properties"));
	title_edit = new QLineEdit(setting.event_name);
	code_edit = new QSpinBox();
	code_edit->setRange(1, 999);
	code_edit->setValue(setting.first_code);
	symbol_scale_edit = Util::SpinBox::create(0, 25.0, 400.0, tr("%"), 5.0);
	symbol_scale_edit->setValue(100 * setting.symbol_scale);
	courses_edit = new QPlainTextEdit();
	courses_edit->setPlaceholderText(tr("One name per line, e.g.\nLong\nMiddle\nShort"));
	courses_edit->setTabChangesFocus(true);
	courses_edit->setMaximumHeight(120);
	
	auto* form = new QFormLayout();
	form->addRow(tr("Event:"), title_edit);
	form->addRow(tr("First control code:"), code_edit);
	form->addRow(tr("Size of course symbols:"), symbol_scale_edit);
	form->addRow(setting.courses.empty() ? tr("Courses:") : tr("Additional courses:"), courses_edit);
	addButtons(this, form);
}

CourseEventDialog::~CourseEventDialog() = default;


void CourseEventDialog::accept()
{
	new_setting.event_name = title_edit->text().trimmed();
	new_setting.first_code = code_edit->value();
	new_setting.symbol_scale = 0.01 * symbol_scale_edit->value();
	for (auto const& line : courses_edit->toPlainText().split(QLatin1Char('\n')))
	{
		if (line.trimmed().isEmpty())
			continue;
		Course course;
		course.name = line.trimmed();
		new_setting.addCourse(course);
	}
	// Without any content, course setting would not be visible.
	if (new_setting.empty())
		new_setting.addCourse({});
	QDialog::accept();
}


}  // namespace OpenOrienteering
