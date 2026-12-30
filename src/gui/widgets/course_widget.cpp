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

#include "course_widget.h"

#include <algorithm>
#include <cstddef>
#include <iterator>

#include <Qt>
#include <QtGlobal>
#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QImage>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLatin1Char>
#include <QLatin1String>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QModelIndex>
#include <QPixmap>
#include <QSpinBox>
#include <QStringList>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariant>

#include "core/courses/course_layer.h"
#include "core/courses/course_setting.h"
#include "core/map.h"
#include "core/symbols/symbol.h"
#include "gui/util_gui.h"


namespace OpenOrienteering {

namespace {

constexpr int icon_size = 28;

/// Returns the name without the mark for the column.
QString symbolName(const Map& layer, const Symbol& symbol)
{
	auto name = layer.translate(symbol.getName());
	if (name.startsWith(QLatin1Char('|')) && name.length() > 3)
		name = name.mid(3).trimmed();
	return name;
}

QIcon symbolIcon(const Map& layer, const Symbol& symbol)
{
	return QIcon(QPixmap::fromImage(symbol.createIcon(layer, icon_size, true)));
}


/**
 * Offers the symbols for the columns C to H of the control description.
 */
class DescriptionDelegate : public QStyledItemDelegate
{
public:
	DescriptionDelegate(Map& map, QObject* parent) : QStyledItemDelegate(parent), map(map) {}
	
	QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& /*option*/, const QModelIndex& index) const override
	{
		auto* box = new QComboBox(parent);
		box->setEditable(true);
		box->setIconSize({icon_size, icon_size});
		box->addItem(QString{}, QString{});
		auto& layer = map.courseLayer();
		for (auto const* symbol : layer.descriptionSymbols(index.column() - 1))
			box->addItem(symbolIcon(layer.map(), *symbol), symbolName(layer.map(), *symbol), symbol->getNumberAsString());
		box->view()->setMinimumWidth(250);
		return box;
	}
	
	void setEditorData(QWidget* editor, const QModelIndex& index) const override
	{
		auto* box = static_cast<QComboBox*>(editor);
		auto const value = index.data(Qt::UserRole).toString();
		auto const item = box->findData(value);
		if (item >= 0)
			box->setCurrentIndex(item);
		else
			box->setEditText(value);
	}
	
	void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override
	{
		auto* box = static_cast<QComboBox*>(editor);
		auto const text = box->currentText().trimmed();
		auto const item = box->findText(text);
		auto const value = item >= 0 ? box->itemData(item).toString() : text;
		if (value != index.data(Qt::UserRole).toString())
			model->setData(index, value, Qt::UserRole);
	}
	
private:
	Map& map;
};

}  // namespace


CourseWidget::CourseWidget(Map& map, const std::vector<QAction*>& tool_actions, const std::vector<QAction*>& output_actions, QWidget* parent)
: QWidget(parent)
, map(map)
{
	event_edit = new QLineEdit();
	
	course_box = new QComboBox();
	course_box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	auto* add_course_button = new QToolButton();
	add_course_button->setIcon(QIcon(QString::fromLatin1(":/images/plus.png")));
	add_course_button->setToolTip(tr("Add course"));
	delete_course_button = new QToolButton();
	delete_course_button->setIcon(QIcon(QString::fromLatin1(":/images/minus.png")));
	delete_course_button->setToolTip(tr("Delete course"));
	auto* course_layout = new QHBoxLayout();
	course_layout->addWidget(course_box, 1);
	course_layout->addWidget(add_course_button);
	course_layout->addWidget(delete_course_button);
	
	auto* top_layout = new QFormLayout();
	top_layout->addRow(tr("Event:"), event_edit);
	top_layout->addRow(tr("Course:"), course_layout);
	
	name_edit = new QLineEdit();
	sequence_edit = new QLineEdit();
	sequence_edit->setPlaceholderText(QStringLiteral("S1 31 32 33 F1"));
	sequence_edit->setToolTip(tr("<p>The controls, separated by spaces.</p>"
	                             "<p><b>31 / 32</b>: map exchange or map flip at control 31</p>"
	                             "<p><b>(32 33 | 34)</b>: fork, each runner takes one of the branches</p>"
	                             "<p><b>31 [32 33 31 | 34 35 31]</b>: loops, each runner takes all of the loops, in different order</p>"));
	climb_edit = Util::SpinBox::create(0, 9999, tr("m", "meters"), 5);
	variation_box = new QComboBox();
	part_box = new QComboBox();
	info_label = new QLabel();
	info_label->setWordWrap(true);
	
	course_panel = new QWidget();
	auto* course_form = new QFormLayout(course_panel);
	course_form->setContentsMargins(0, 0, 0, 0);
	course_form->addRow(tr("Name:"), name_edit);
	course_form->addRow(tr("Controls:"), sequence_edit);
	course_form->addRow(tr("Climb:"), climb_edit);
	course_form->addRow(tr("Variation:"), variation_box);
	course_form->addRow(tr("Map part:"), part_box);
	course_form->addRow(info_label);
	
	auto* tools_layout = new QHBoxLayout();
	for (auto* action : tool_actions)
	{
		auto* button = new QToolButton();
		button->setDefaultAction(action);
		button->setToolButtonStyle(Qt::ToolButtonTextOnly);
		tools_layout->addWidget(button);
	}
	tools_layout->addStretch(1);
	
	controls_table = new QTableWidget(0, 1 + CourseControl::num_columns);
	controls_table->setHorizontalHeaderLabels({tr("Code"), QStringLiteral("C"), QStringLiteral("D"), QStringLiteral("E"), QStringLiteral("F"), QStringLiteral("G"), QStringLiteral("H")});
	QStringList const column_tips = {
	    tr("Control code"), tr("Which of any similar feature"), tr("Control feature"), tr("Appearance"),
	    tr("Dimensions or combinations"), tr("Location of the control flag"), tr("Other information")
	};
	for (int i = 0; i < column_tips.size(); ++i)
		controls_table->horizontalHeaderItem(i)->setToolTip(column_tips[i]);
	controls_table->setIconSize({icon_size, icon_size});
	controls_table->setMinimumHeight(5 * icon_size);
	controls_table->verticalHeader()->hide();
	controls_table->verticalHeader()->setDefaultSectionSize(icon_size + 6);
	controls_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	controls_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	controls_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
	auto* delegate = new DescriptionDelegate(map, this);
	for (int i = 1; i <= CourseControl::num_columns; ++i)
		controls_table->setItemDelegateForColumn(i, delegate);
	
	auto* delete_controls_button = new QToolButton();
	delete_controls_button->setText(tr("Delete selected controls"));
	visible_check = new QCheckBox(tr("Show courses"));
	description_check = new QCheckBox(tr("Show control description"));
	symbol_scale_edit = Util::SpinBox::create(0, 25.0, 400.0, tr("%"), 5.0);
	auto* output_button = new QToolButton();
	output_button->setText(tr("Output"));
	output_button->setPopupMode(QToolButton::InstantPopup);
	auto* output_menu = new QMenu(output_button);
	for (auto* action : output_actions)
		output_menu->addAction(action);
	output_button->setMenu(output_menu);
	
	auto* bottom_layout = new QHBoxLayout();
	bottom_layout->addWidget(delete_controls_button);
	bottom_layout->addStretch(1);
	bottom_layout->addWidget(output_button);
	auto* view_layout = new QFormLayout();
	view_layout->addRow(visible_check, description_check);
	view_layout->addRow(tr("Size of course symbols:"), symbol_scale_edit);
	
	auto* layout = new QVBoxLayout(this);
	layout->addLayout(top_layout);
	layout->addWidget(course_panel);
	layout->addLayout(tools_layout);
	layout->addWidget(controls_table, 1);
	layout->addLayout(bottom_layout);
	layout->addLayout(view_layout);
	
	connect(event_edit, &QLineEdit::editingFinished, this, &CourseWidget::changeEventName);
	connect(add_course_button, &QToolButton::clicked, this, &CourseWidget::addCourse);
	connect(delete_course_button, &QToolButton::clicked, this, &CourseWidget::deleteCourse);
	connect(course_box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CourseWidget::updateView);
	connect(name_edit, &QLineEdit::editingFinished, this, &CourseWidget::changeCourse);
	connect(sequence_edit, &QLineEdit::editingFinished, this, &CourseWidget::changeCourse);
	connect(climb_edit, &QSpinBox::editingFinished, this, &CourseWidget::changeCourse);
	connect(variation_box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CourseWidget::updateView);
	connect(part_box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CourseWidget::updateView);
	connect(controls_table, &QTableWidget::cellChanged, this, &CourseWidget::changeControl);
	connect(delete_controls_button, &QToolButton::clicked, this, &CourseWidget::deleteControls);
	connect(visible_check, &QCheckBox::toggled, this, &CourseWidget::updateView);
	connect(description_check, &QCheckBox::toggled, this, &CourseWidget::updateView);
	connect(symbol_scale_edit, &QDoubleSpinBox::editingFinished, this, &CourseWidget::changeSymbolScale);
	connect(&map, &Map::courseSettingChanged, this, &CourseWidget::update);
	
	update();
}


CourseWidget::~CourseWidget() = default;


const Course* CourseWidget::currentCourse() const
{
	auto const index = map.courseView().course;
	auto const& courses = map.courseSetting().courses;
	return (index >= 0 && std::size_t(index) < courses.size()) ? &courses[std::size_t(index)] : nullptr;
}


void CourseWidget::update()
{
	if (updating)
		return;
	updating = true;
	
	auto const& setting = map.courseSetting();
	auto const& view = map.courseView();
	auto const set_text = [](QLineEdit* edit, const QString& text) {
		if (edit->text() != text)
			edit->setText(text);
	};
	set_text(event_edit, setting.event_name);
	
	course_box->clear();
	course_box->addItem(tr("All controls"));
	for (auto const& course : setting.courses)
		course_box->addItem(course.name);
	auto const* course = currentCourse();
	course_box->setCurrentIndex(course ? view.course + 1 : 0);
	delete_course_button->setEnabled(course);
	course_panel->setVisible(course);
	variation_box->clear();
	part_box->clear();
	if (course)
	{
		set_text(name_edit, course->name);
		set_text(sequence_edit, course->sequence);
		climb_edit->setValue(course->climb);
		
		QString error;
		auto const sequence = CourseSequence::parse(course->sequence, &error);
		auto const missing = setting.missingCodes(*course);
		if (!missing.isEmpty())
			error = tr("Unknown controls: %1").arg(missing.join(QLatin1String(", ")));
		
		auto const num_variations = sequence.numVariations();
		auto const variation = qBound(0, view.variation, num_variations - 1);
		for (int i = 0; i < num_variations; ++i)
			variation_box->addItem(num_variations > 1 ? sequence.variationName(i) : tr("None"));
		variation_box->setCurrentIndex(variation);
		variation_box->setEnabled(num_variations > 1);
		
		auto const items = sequence.items(variation);
		auto const num_parts = int(CourseSetting::mapParts(items).size()) - 1;
		part_box->addItem(tr("Whole course"));
		for (int i = 0; i < num_parts && num_parts > 1; ++i)
			part_box->addItem(tr("Part %1").arg(i + 1));
		part_box->setCurrentIndex(view.part + 1 < part_box->count() ? view.part + 1 : 0);
		part_box->setEnabled(num_parts > 1);
		
		if (error.isEmpty())
		{
			auto const num_controls = int(std::count_if(begin(items), end(items), [&setting](const CourseItem& item) {
				auto const* control = setting.findControl(item.code);
				return control && control->type == CourseControl::Control;
			}));
			info_label->setText(tr("%n control(s)", nullptr, num_controls) + QLatin1String(", ")
			                    + QLocale().toString(0.001 * setting.length(items, map.getScaleDenominator()), 'f', 2) + QLatin1String(" km"));
		}
		else
		{
			info_label->setText(QLatin1String("<b>") + error.toHtmlEscaped() + QLatin1String("</b>"));
		}
	}
	
	visible_check->setChecked(view.visible);
	description_check->setChecked(view.show_description);
	symbol_scale_edit->setValue(100 * setting.symbol_scale);
	updateControls();
	
	updating = false;
}


void CourseWidget::updateControls()
{
	auto const& setting = map.courseSetting();
	
	// The controls of the current course, or all controls
	std::vector<const CourseControl*> controls;
	if (auto const* course = currentCourse())
	{
		auto const codes = CourseSequence::parse(course->sequence).codes();
		for (auto const& code : codes)
		{
			if (auto const* control = setting.findControl(code))
				controls.push_back(control);
		}
	}
	else
	{
		for (auto const& control : setting.controls)
			controls.push_back(&control);
	}
	
	auto& layer = map.courseLayer();
	controls_table->setRowCount(int(controls.size()));
	for (std::size_t row = 0; row < controls.size(); ++row)
	{
		auto const& control = *controls[row];
		auto* code_item = new QTableWidgetItem(control.code);
		code_item->setData(Qt::UserRole, control.code);
		controls_table->setItem(int(row), 0, code_item);
		for (int column = 0; column < CourseControl::num_columns; ++column)
		{
			auto const& value = control.description[std::size_t(column)];
			auto* item = new QTableWidgetItem();
			item->setData(Qt::UserRole, value);
			auto const* symbol = layer.symbol(value);
			if (symbol && symbol->getType() == Symbol::Point)
			{
				item->setIcon(symbolIcon(layer.map(), *symbol));
				item->setToolTip(symbolName(layer.map(), *symbol));
			}
			else
			{
				item->setText(value);
			}
			controls_table->setItem(int(row), column + 1, item);
		}
	}
}


void CourseWidget::updateView()
{
	if (updating)
		return;
	auto view = map.courseView();
	auto const course = course_box->currentIndex() - 1;
	if (course != view.course)
	{
		view.course = course;
		view.variation = 0;
		view.part = -1;
	}
	else
	{
		view.variation = qMax(0, variation_box->currentIndex());
		view.part = part_box->currentIndex() - 1;
	}
	view.visible = visible_check->isChecked();
	view.show_description = description_check->isChecked();
	map.setCourseView(view);
}


void CourseWidget::changeEventName()
{
	if (updating || event_edit->text() == map.courseSetting().event_name)
		return;
	auto setting = map.courseSetting();
	setting.event_name = event_edit->text();
	map.changeCourseSetting(setting);
}


void CourseWidget::changeCourse()
{
	auto const* course = currentCourse();
	if (updating || !course)
		return;
	auto const name = name_edit->text().trimmed();
	auto const sequence = sequence_edit->text().trimmed();
	if (name == course->name && sequence == course->sequence && climb_edit->value() == course->climb)
		return;
	auto setting = map.courseSetting();
	auto& changed = setting.courses[std::size_t(map.courseView().course)];
	if (!name.isEmpty())
		changed.name = name;
	changed.sequence = sequence;
	changed.climb = climb_edit->value();
	map.changeCourseSetting(setting);
}


void CourseWidget::changeControl(int row, int column)
{
	if (updating)
		return;
	auto const code = controls_table->item(row, 0)->data(Qt::UserRole).toString();
	auto setting = map.courseSetting();
	auto* control = setting.findControl(code);
	if (!control)
		return;
	if (column == 0)
	{
		auto const new_code = controls_table->item(row, 0)->text().trimmed();
		if (!setting.renameControl(code, new_code))
			setting = map.courseSetting();  // The invalid code is reset by update().
	}
	else
	{
		control->description[std::size_t(column) - 1] = controls_table->item(row, column)->data(Qt::UserRole).toString();
	}
	// The table must not be changed while the editor is active.
	QTimer::singleShot(0, this, [this, setting]() { map.changeCourseSetting(setting); });
}


void CourseWidget::changeSymbolScale()
{
	auto const scale = 0.01 * symbol_scale_edit->value();
	if (updating || qAbs(scale - map.courseSetting().symbol_scale) < 0.005)
		return;
	auto setting = map.courseSetting();
	setting.symbol_scale = scale;
	map.changeCourseSetting(setting);
}


void CourseWidget::addCourse()
{
	auto setting = map.courseSetting();
	auto const name_exists = [&setting](const QString& name) {
		return std::any_of(begin(setting.courses), end(setting.courses), [&name](const Course& course) { return course.name == name; });
	};
	Course course;
	auto number = int(setting.courses.size()) + 1;
	do
		course.name = tr("Course %1").arg(number++);
	while (name_exists(course.name));
	// Most courses have got the same start and finish.
	auto const add_first = [&](CourseControl::Type type) {
		auto const it = std::find_if(begin(setting.controls), end(setting.controls), [type](const CourseControl& control) { return control.type == type; });
		if (it != end(setting.controls))
			course.sequence = QString(course.sequence + QLatin1Char(' ') + it->code).trimmed();
	};
	add_first(CourseControl::Start);
	add_first(CourseControl::Finish);
	setting.courses.push_back(course);
	
	auto view = map.courseView();
	view.visible = true;
	view.course = int(setting.courses.size()) - 1;
	view.variation = 0;
	view.part = -1;
	map.changeCourseSetting(setting);
	map.setCourseView(view);
}


void CourseWidget::deleteCourse()
{
	if (!currentCourse())
		return;
	auto setting = map.courseSetting();
	auto view = map.courseView();
	setting.courses.erase(begin(setting.courses) + view.course);
	view.course = -1;
	map.setCourseView(view);
	map.changeCourseSetting(setting);
}


void CourseWidget::deleteControls()
{
	QStringList codes;
	for (auto const& index : controls_table->selectionModel()->selectedRows())
		codes.push_back(controls_table->item(index.row(), 0)->data(Qt::UserRole).toString());
	if (codes.isEmpty())
		return;
	auto setting = map.courseSetting();
	for (auto const& code : codes)
		setting.removeControl(code);
	map.changeCourseSetting(setting);
}


}  // namespace OpenOrienteering
