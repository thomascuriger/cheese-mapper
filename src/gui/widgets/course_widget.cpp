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

#include <Qt>
#include <QtGlobal>
#include <QAbstractItemDelegate>
#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDesktopWidget>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLatin1Char>
#include <QLatin1String>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QLocale>
#include <QMenu>
#include <QPalette>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QRgb>
#include <QSignalBlocker>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVariant>

#include "core/courses/course_layer.h"
#include "core/map.h"
#include "core/symbols/symbol.h"


namespace OpenOrienteering {

namespace {

constexpr int icon_size = 28;
constexpr int num_columns = 8;

/// Returns the name without the mark for the column.
QString symbolName(const Map& layer, const Symbol& symbol)
{
	auto name = layer.translate(symbol.getName());
	if (name.startsWith(QLatin1Char('|')) && name.length() > 3)
		name = name.mid(3).trimmed();
	return name;
}

}  // namespace


CourseWidget::CourseWidget(Map& map, const std::vector<QAction*>& control_actions, const std::vector<QAction*>& output_actions, QWidget* parent)
: QWidget(parent)
, map(map)
, control_actions(control_actions)
{
	table = new QTableWidget(0, num_columns);
	table->setHorizontalHeaderLabels({ QString{}, QStringLiteral("B"), QStringLiteral("C"), QStringLiteral("D"), QStringLiteral("E"), QStringLiteral("F"), QStringLiteral("G"), QStringLiteral("H") });
	table->horizontalHeaderItem(0)->setText(QStringLiteral("A"));
	QStringList const column_tips = {
	    tr("Control number"), tr("Control code"), tr("Which of any similar feature"), tr("Control feature"), tr("Appearance"),
	    tr("Dimensions or combinations"), tr("Location of the control flag"), tr("Other information")
	};
	for (int i = 0; i < column_tips.size(); ++i)
		table->horizontalHeaderItem(i)->setToolTip(column_tips[i]);
	table->setIconSize({icon_size, icon_size});
	table->verticalHeader()->hide();
	table->verticalHeader()->setDefaultSectionSize(icon_size + 6);
	table->horizontalHeader()->setMinimumSectionSize(icon_size + 4);
	table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	table->setSelectionMode(QAbstractItemView::NoSelection);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setContextMenuPolicy(Qt::CustomContextMenu);
	table->setMinimumWidth(num_columns * (icon_size + 6) + 24);
	table->setMinimumHeight(5 * icon_size);
	// Like the printed control description
	auto palette = table->palette();
	palette.setColor(QPalette::Base, Qt::white);
	palette.setColor(QPalette::Text, Qt::black);
	table->setPalette(palette);
	
	info_label = new QLabel();
	info_label->setWordWrap(true);
	
	sequence_edit = new QLineEdit();
	sequence_edit->setPlaceholderText(QStringLiteral("S1 31 32 33 F1"));
	sequence_edit->setToolTip(tr("<p>The controls, separated by spaces.</p>"
	                             "<p><b>31 / 32</b>: map exchange or map flip at control 31</p>"
	                             "<p><b>(32 33 | 34)</b>: fork, each runner takes one of the branches</p>"
	                             "<p><b>31 [32 33 31 | 34 35 31]</b>: loops, each runner takes all of the loops, in different order</p>"));
	variation_label = new QLabel(tr("Variation:"));
	variation_box = new QComboBox();
	part_label = new QLabel(tr("Map part:"));
	part_box = new QComboBox();
	
	course_panel = new QWidget();
	auto* course_form = new QFormLayout(course_panel);
	course_form->setContentsMargins(0, 0, 0, 0);
	course_form->addRow(tr("Order:"), sequence_edit);
	course_form->addRow(variation_label, variation_box);
	course_form->addRow(part_label, part_box);
	
	visible_check = new QCheckBox(tr("Show courses"));
	description_check = new QCheckBox(tr("Description on the map"));
	auto* output_button = new QToolButton();
	output_button->setText(tr("Print / Export"));
	output_button->setPopupMode(QToolButton::InstantPopup);
	auto* output_menu = new QMenu(output_button);
	for (auto* action : output_actions)
		output_menu->addAction(action);
	output_button->setMenu(output_menu);
	auto* bottom_layout = new QHBoxLayout();
	bottom_layout->addWidget(visible_check);
	bottom_layout->addWidget(description_check);
	bottom_layout->addStretch(1);
	bottom_layout->addWidget(output_button);
	
	auto* layout = new QVBoxLayout(this);
	layout->addWidget(table, 1);
	layout->addWidget(info_label);
	layout->addWidget(course_panel);
	layout->addLayout(bottom_layout);
	
	connect(table, &QTableWidget::cellClicked, this, &CourseWidget::cellClicked);
	connect(table->itemDelegate(), &QAbstractItemDelegate::closeEditor, this, [this]() { QTimer::singleShot(0, this, &CourseWidget::update); });
	connect(table, &QTableWidget::cellChanged, this, &CourseWidget::cellChanged);
	connect(table, &QWidget::customContextMenuRequested, this, &CourseWidget::showContextMenu);
	connect(sequence_edit, &QLineEdit::editingFinished, this, &CourseWidget::changeSequence);
	connect(variation_box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CourseWidget::updateView);
	connect(part_box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CourseWidget::updateView);
	connect(visible_check, &QCheckBox::toggled, this, &CourseWidget::updateView);
	connect(description_check, &QCheckBox::toggled, this, &CourseWidget::updateView);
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


const QIcon& CourseWidget::symbolIcon(const QString& number)
{
	auto it = icons.find(number);
	if (it == icons.end())
	{
		QIcon icon;
		auto& layer = map.courseLayer();
		if (auto const* symbol = layer.symbol(number))
		{
			// Remove the white background, for selected rows
			auto image = symbol->createIcon(layer.map(), icon_size, true).convertToFormat(QImage::Format_ARGB32);
			for (int y = 0; y < image.height(); ++y)
			{
				for (int x = 0; x < image.width(); ++x)
				{
					auto const pixel = image.pixel(x, y);
					auto const alpha = 255 - qMin(qRed(pixel), qMin(qGreen(pixel), qBlue(pixel)));
					image.setPixel(x, y, qRgba(qRed(pixel), qGreen(pixel), qBlue(pixel), qMin(alpha, qAlpha(pixel))));
				}
			}
			icon = QIcon(QPixmap::fromImage(image));
		}
		it = icons.insert(number, icon);
	}
	return *it;
}


void CourseWidget::update()
{
	if (updating)
		return;
	updating = true;
	
	auto const& setting = map.courseSetting();
	auto const& view = map.courseView();
	auto const* course = currentCourse();
	course_panel->setVisible(course);
	variation_box->clear();
	part_box->clear();
	if (course)
	{
		if (sequence_edit->text() != course->sequence)
			sequence_edit->setText(course->sequence);
		
		QString error;
		auto const sequence = CourseSequence::parse(course->sequence, &error);
		auto const missing = setting.missingCodes(*course);
		if (!missing.isEmpty())
			error = tr("Unknown controls: %1").arg(missing.join(QLatin1String(", ")));
		
		auto const num_variations = sequence.numVariations();
		auto const variation = qBound(0, view.variation, num_variations - 1);
		for (int i = 0; i < num_variations && num_variations > 1; ++i)
			variation_box->addItem(sequence.variationName(i));
		variation_box->setCurrentIndex(num_variations > 1 ? variation : -1);
		variation_label->setVisible(num_variations > 1);
		variation_box->setVisible(num_variations > 1);
		
		auto const items = sequence.items(variation);
		auto const num_parts = int(CourseSetting::mapParts(items).size()) - 1;
		part_box->addItem(tr("Whole course"));
		for (int i = 0; i < num_parts && num_parts > 1; ++i)
			part_box->addItem(tr("Part %1").arg(i + 1));
		part_box->setCurrentIndex(view.part + 1 < part_box->count() ? view.part + 1 : 0);
		part_label->setVisible(num_parts > 1);
		part_box->setVisible(num_parts > 1);
		
		if (!error.isEmpty())
			info_label->setText(QLatin1String("<b>") + error.toHtmlEscaped() + QLatin1String("</b>"));
		else if (items.empty())
			info_label->setText(tr("Choose \"Start\", \"Control\" or \"Finish\" above the map, and click on the map."));
		else
			info_label->setText(tr("Click a box in the columns C to H to choose the symbol."));
	}
	else
	{
		auto const unused = setting.unusedControls();
		if (setting.courses.empty())
			info_label->setText(tr("There are no courses yet. Choose \"Add course\" above the map."));
		else if (!unused.isEmpty())
			info_label->setText(tr("Not used in any course: %1").arg(unused.join(QLatin1String(", "))));
		else
			info_label->setText(tr("Click a box in the columns C to H to choose the symbol."));
	}
	
	visible_check->setChecked(view.visible);
	description_check->setChecked(view.show_description);
	updateTable();
	
	updating = false;
}


QTableWidgetItem* CourseWidget::setCell(int row, int column, const QString& text, bool bold, bool editable)
{
	auto* item = new QTableWidgetItem(text);
	item->setTextAlignment(Qt::AlignCenter);
	item->setFlags(editable ? (Qt::ItemIsEnabled | Qt::ItemIsEditable) : Qt::ItemIsEnabled);
	if (bold)
	{
		auto font = item->font();
		font.setBold(true);
		item->setFont(font);
	}
	table->setItem(row, column, item);
	return item;
}


void CourseWidget::updateTable()
{
	auto const& setting = map.courseSetting();
	auto const& view = map.courseView();
	auto const* course = currentCourse();
	auto const scale = map.getScaleDenominator();
	auto const locale = QLocale();
	
	rows.clear();
	rows.push_back({Row::Title, {}, -1});
	if (course && !course->classes.isEmpty())
		rows.push_back({Row::Classes, {}, -1});
	rows.push_back({Row::Name, {}, -1});
	std::vector<CourseItem> items;
	if (course)
	{
		auto const sequence = CourseSequence::parse(course->sequence);
		items = sequence.items(qBound(0, view.variation, sequence.numVariations() - 1));
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			if (setting.findControl(items[i].code))
				rows.push_back({Row::Control, items[i].code, int(i)});
		}
	}
	else
	{
		for (std::size_t i = 0; i < setting.controls.size(); ++i)
			rows.push_back({Row::Control, setting.controls[i].code, int(i)});
		std::stable_sort(begin(rows), end(rows), [&setting](const Row& a, const Row& b) {
			if (a.type != Row::Control || b.type != Row::Control)
				return a.type < b.type;
			auto const* first = setting.findControl(a.code);
			auto const* second = setting.findControl(b.code);
			if (first->type != second->type)
				return first->type < second->type;
			return a.code.toInt() < b.code.toInt();
		});
	}
	
	const QSignalBlocker block(table);
	table->clearSpans();
	table->setRowCount(int(rows.size()));
	active_row = -1;
	auto number = course ? course->first_number - 1 : 0;
	for (int row = 0; row < int(rows.size()); ++row)
	{
		auto const& data = rows[std::size_t(row)];
		for (int column = 0; column < num_columns; ++column)
			setCell(row, column, {});
		switch (data.type)
		{
		case Row::Title:
			table->setSpan(row, 0, 1, num_columns);
			setCell(row, 0, setting.event_name.isEmpty() ? tr("Event") : setting.event_name, true, true)->setToolTip(tr("Click to edit"));
			if (setting.event_name.isEmpty())
				table->item(row, 0)->setForeground(QColor(Qt::gray));
			continue;
		case Row::Classes:
			table->setSpan(row, 0, 1, num_columns);
			setCell(row, 0, course->classes, false, true)->setToolTip(tr("Click to edit"));
			continue;
		case Row::Name:
			if (!course)
			{
				table->setSpan(row, 0, 1, num_columns);
				setCell(row, 0, tr("All controls"), true);
				continue;
			}
			table->setSpan(row, 0, 1, 3);
			table->setSpan(row, 3, 1, 3);
			table->setSpan(row, 6, 1, 2);
			setCell(row, 0, course->name, true, true)->setToolTip(tr("Click to edit"));
			setCell(row, 3, course->score ? tr("Score") : QString(locale.toString(0.001 * setting.length(items, scale), 'f', 1) + QLatin1String(" km")), true);
			setCell(row, 6, course->climb > 0 ? QString(QString::number(course->climb) + QLatin1String(" m")) : QString{}, true, true)->setToolTip(tr("Climb: Click to edit"));
			continue;
		case Row::Control:
			break;
		}
		
		auto const& control = *setting.findControl(data.code);
		auto const is_selected = view.selected == data.index && view.selection == (course ? CourseView::ItemSelected : CourseView::ControlSelected);
		if (control.type == CourseControl::Finish && course)
		{
			table->setSpan(row, 0, 1, num_columns);
			auto route = control.description[0];
			if (!route.startsWith(QLatin1String("14.")))
				route = QStringLiteral("14.3");
			auto const* symbol = map.courseLayer().symbol(route);
			auto text = symbol ? symbolName(map.courseLayer().map(), *symbol) : tr("Finish");
			if (data.index > 0 && !course->score)
			{
				auto const distance = setting.length({ items[std::size_t(data.index) - 1], items[std::size_t(data.index)] }, scale);
				text = QString::number(qRound(distance / 10) * 10) + QLatin1String(" m  -  ") + text;
			}
			auto* item = setCell(row, 0, text);
			item->setToolTip(text);
		}
		else
		{
			if (control.type == CourseControl::Control)
			{
				++number;
				if (course && !course->score)
					setCell(row, 0, QString::number(number), true);
			}
			else
			{
				setCell(row, 0, {})->setIcon(symbolIcon(control.type == CourseControl::Start ? QStringLiteral("701") : QStringLiteral("706")));
			}
			setCell(row, 1, control.code, false, true);
			for (int column = 0; column < CourseControl::num_columns; ++column)
			{
				auto const& value = control.description[std::size_t(column)];
				auto const* symbol = map.courseLayer().symbol(value);
				if (value.isEmpty())
					continue;
				if (symbol && symbol->getType() == Symbol::Point)
				{
					auto* item = setCell(row, column + 2, {});
					item->setIcon(symbolIcon(value));
					item->setToolTip(symbolName(map.courseLayer().map(), *symbol));
				}
				else
				{
					setCell(row, column + 2, value)->setToolTip(value);
				}
			}
		}
		if (is_selected)
		{
			active_row = row;
			for (int column = 0; column < num_columns; ++column)
				table->item(row, column)->setBackground(QColor(255, 235, 130));
		}
	}
	if (active_row >= 0)
		table->scrollToItem(table->item(active_row, 0));
}


void CourseWidget::updateView()
{
	if (updating)
		return;
	auto view = map.courseView();
	auto const variation = qMax(0, variation_box->currentIndex());
	if (variation != view.variation)
		view.select(CourseView::NoSelection, -1);
	view.variation = variation;
	view.part = part_box->currentIndex() - 1;
	view.visible = visible_check->isChecked();
	view.show_description = description_check->isChecked();
	map.setCourseView(view);
}


void CourseWidget::changeSequence()
{
	auto const* course = currentCourse();
	auto const sequence = sequence_edit->text().simplified();
	if (updating || !course || sequence == course->sequence)
		return;
	auto view = map.courseView();
	auto setting = map.courseSetting();
	setting.courses[std::size_t(view.course)].sequence = sequence;
	view.select(CourseView::NoSelection, -1);
	map.changeCourseSetting(setting);
	map.setCourseView(view);
}


void CourseWidget::cellClicked(int row, int column)
{
	if (row < 0 || std::size_t(row) >= rows.size())
		return;
	auto const data = rows[std::size_t(row)];
	if (data.type != Row::Control)
	{
		auto* item = table->item(row, column);
		if (item && item->flags().testFlag(Qt::ItemIsEditable))
		{
			if (data.type == Row::Title && map.courseSetting().event_name.isEmpty())
			{
				const QSignalBlocker block(table);
				item->setText({});
			}
			table->editItem(item);
		}
		return;
	}
	if (row != active_row)
	{
		auto view = map.courseView();
		view.select(currentCourse() ? CourseView::ItemSelected : CourseView::ControlSelected, data.index);
		map.setCourseView(view);
		// The code can be edited by another click, but the symbols are available immediately.
		if (column < 2 || std::size_t(row) >= rows.size() || rows[std::size_t(row)].code != data.code)
			return;
	}
	auto const* control = map.courseSetting().findControl(data.code);
	if (!control)
		return;
	if (control->type == CourseControl::Finish && column != 1)
		showSymbols(row, 2);  // The type of route to the finish
	else if (column == 1)
		table->editItem(table->item(row, column));
	else if (column >= 2)
		showSymbols(row, column);
}


void CourseWidget::cellChanged(int row, int column)
{
	if (updating || std::size_t(row) >= rows.size())
		return;
	auto const data = rows[std::size_t(row)];
	auto const text = table->item(row, column)->text().trimmed();
	auto setting = map.courseSetting();
	auto const course = map.courseView().course;
	switch (data.type)
	{
	case Row::Title:
		setting.event_name = text;
		break;
	case Row::Classes:
		setting.courses[std::size_t(course)].classes = text;
		break;
	case Row::Name:
		if (column == 0)
		{
			if (!setting.renameCourse(std::size_t(course), text))
			{
				QTimer::singleShot(0, this, &CourseWidget::update);
				return;
			}
		}
		else
		{
			auto digits = QString(text).remove(QLatin1Char('m')).trimmed();
			setting.courses[std::size_t(course)].climb = qMax(0, digits.toInt());
		}
		break;
	case Row::Control:
		if (!setting.renameControl(data.code, text))
		{
			// The code is invalid or in use.
			QTimer::singleShot(0, this, &CourseWidget::update);
			return;
		}
		break;
	}
	// The table must not be changed while the editor is active.
	QTimer::singleShot(0, this, [this, setting]() { map.changeCourseSetting(setting); });
}


void CourseWidget::setDescription(const QString& code, int column, const QString& value)
{
	auto setting = map.courseSetting();
	auto* control = setting.findControl(code);
	if (!control || control->description[std::size_t(column)] == value)
		return;
	control->description[std::size_t(column)] = value;
	map.changeCourseSetting(setting);
}


void CourseWidget::showContextMenu(const QPoint& position)
{
	auto const row = table->rowAt(position.y());
	if (row < 0 || std::size_t(row) >= rows.size() || rows[std::size_t(row)].type != Row::Control)
		return;
	if (row != active_row)
		cellClicked(row, 0);
	QMenu menu;
	for (auto* action : control_actions)
		menu.addAction(action);
	menu.exec(table->viewport()->mapToGlobal(position));
}


void CourseWidget::showSymbols(int row, int column)
{
	auto const code = rows[std::size_t(row)].code;
	auto const description_column = column - 2;
	auto const& control = *map.courseSetting().findControl(code);
	auto const value = control.description[std::size_t(description_column)];
	auto const is_finish = control.type == CourseControl::Finish;
	
	auto* popup = new QFrame(this, Qt::Popup);
	popup->setObjectName(QStringLiteral("symbols"));
	popup->setAttribute(Qt::WA_DeleteOnClose);
	popup->setFrameStyle(QFrame::StyledPanel | QFrame::Raised);
	auto* list = new QListWidget();
	list->setViewMode(QListView::IconMode);
	list->setResizeMode(QListView::Adjust);
	list->setMovement(QListView::Static);
	list->setUniformItemSizes(true);
	list->setMouseTracking(true);
	list->setIconSize({icon_size, icon_size});
	list->setGridSize({icon_size + 8, icon_size + 8});
	auto list_palette = list->palette();
	list_palette.setColor(QPalette::Base, Qt::white);
	list->setPalette(list_palette);
	
	// An empty box removes the symbol.
	QPixmap empty(icon_size, icon_size);
	empty.fill(Qt::white);
	auto* clear_item = new QListWidgetItem(QIcon(empty), QString{}, list);
	clear_item->setToolTip(tr("Empty"));
	clear_item->setData(Qt::UserRole, QString{});
	auto& layer = map.courseLayer();
	QStringList numbers;
	if (is_finish)
	{
		numbers = QStringList{ QStringLiteral("14.1"), QStringLiteral("14.2"), QStringLiteral("14.3") };
	}
	else
	{
		for (auto const* symbol : layer.descriptionSymbols(description_column))
			numbers.push_back(symbol->getNumberAsString());
	}
	for (auto const& number : numbers)
	{
		auto const* symbol = layer.symbol(number);
		if (!symbol)
			continue;
		auto* item = new QListWidgetItem(symbolIcon(number), QString{}, list);
		item->setToolTip(symbolName(layer.map(), *symbol));
		item->setData(Qt::UserRole, number);
		if (number == value)
			list->setCurrentItem(item);
	}
	
	auto* name_label = new QLabel(tr("Choose a symbol"));
	auto* text_edit = new QLineEdit(layer.symbol(value) ? QString{} : value);
	text_edit->setPlaceholderText(tr("Text, e.g. 2.0 or 3x4"));
	auto* layout = new QVBoxLayout(popup);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->addWidget(list, 1);
	layout->addWidget(name_label);
	layout->addWidget(text_edit);
	text_edit->setVisible(!is_finish);
	
	connect(list, &QListWidget::itemEntered, name_label, [name_label](QListWidgetItem* item) { name_label->setText(item->toolTip()); });
	connect(list, &QListWidget::itemClicked, this, [this, popup, code, description_column](QListWidgetItem* item) {
		auto const new_value = item->data(Qt::UserRole).toString();
		popup->close();
		setDescription(code, description_column, new_value);
	});
	connect(text_edit, &QLineEdit::returnPressed, this, [this, popup, text_edit, code, description_column]() {
		auto const new_value = text_edit->text().trimmed();
		popup->close();
		setDescription(code, description_column, new_value);
	});
	
	auto const num_rows = list->count() / 9 + 1;
	popup->resize(9 * (icon_size + 8) + 36, qBound(150, num_rows * (icon_size + 8) + 80, 420));
	auto const cell = table->visualRect(table->model()->index(row, column));
	auto position = table->viewport()->mapToGlobal(cell.bottomLeft());
	auto const screen = QApplication::desktop()->availableGeometry(table);
	position.setX(qMax(screen.left(), qMin(position.x(), screen.right() - popup->width())));
	if (position.y() + popup->height() > screen.bottom())
		position.setY(qMax(screen.top(), table->viewport()->mapToGlobal(cell.topLeft()).y() - popup->height()));
	popup->move(position);
	popup->show();
	if (description_column == 3 && !is_finish)
		text_edit->setFocus();
}


}  // namespace OpenOrienteering
