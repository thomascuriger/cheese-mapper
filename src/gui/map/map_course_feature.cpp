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

#include "map_course_feature.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <utility>

#include <Qt>
#include <QtGlobal>
#include <QAbstractButton>
#include <QAction>
#include <QColor>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLatin1Char>
#include <QLatin1String>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPolygonF>
#include <QProgressDialog>
#include <QPushButton>
#include <QRectF>
#include <QSaveFile>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#ifdef QT_PRINTSUPPORT_LIB
#  include <QPrinter>
#  include "core/map_printer.h"
#endif

#include "core/courses/course_layer.h"
#include "core/courses/course_setting.h"
#include "core/georeferencing.h"
#include "core/map.h"
#include "core/symbols/symbol.h"
#include "fileformats/course_data_export.h"
#include "gui/course_description_dialog.h"
#include "gui/course_dialogs.h"
#include "gui/file_dialog.h"
#include "gui/main_window.h"
#include "gui/util_gui.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_editor_p.h"
#include "gui/map/map_widget.h"
#include "gui/widgets/course_bar.h"
#include "gui/widgets/course_widget.h"


namespace OpenOrienteering {

namespace {

/// A page of the output
struct CoursePage
{
	CourseView view;
	QString file_name;
};

std::vector<CoursePage> coursePages(const CourseSetting& setting)
{
	std::vector<CoursePage> pages;
	QStringList names;
	for (std::size_t i = 0; i < setting.courses.size(); ++i)
	{
		auto const& course = setting.courses[i];
		auto const sequence = CourseSequence::parse(course.sequence);
		if (sequence.empty())
			continue;
		for (int variation = 0; variation < sequence.numVariations(); ++variation)
		{
			auto const num_parts = int(CourseSetting::mapParts(sequence.items(variation)).size()) - 1;
			for (int part = 0; part < num_parts; ++part)
			{
				auto name = CourseDataExport::fullName(course, sequence, variation);
				if (num_parts > 1)
					name += QLatin1Char('-') + QString::number(part + 1);
				for (auto& c : name)
				{
					if (!c.isLetterOrNumber() && c != QLatin1Char('-') && c != QLatin1Char(' '))
						c = QLatin1Char('_');
				}
				// The file system may be case-insensitive.
				auto unique_name = name;
				for (int n = 2; names.contains(unique_name, Qt::CaseInsensitive); ++n)
					unique_name = name + QLatin1Char('_') + QString::number(n);
				names.push_back(unique_name);
				
				CourseView view;
				view.course = int(i);
				view.variation = variation;
				view.part = num_parts > 1 ? part : -1;
				pages.push_back({view, unique_name + QLatin1String(".pdf")});
			}
		}
	}
	return pages;
}


enum class ToolIcon
{
	Add,
	Select,
	Start,
	Control,
	Finish,
	Description,
	Special
};

/// Draws an icon in the style of the course symbols.
QIcon toolIcon(ToolIcon type)
{
	QPixmap pixmap(48, 48);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	auto const purple = QColor(166, 38, 170);
	painter.setPen(QPen(purple, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	switch (type)
	{
	case ToolIcon::Add:
		painter.setPen(QPen(purple, 6, Qt::SolidLine, Qt::RoundCap));
		painter.drawLine(24, 10, 24, 38);
		painter.drawLine(10, 24, 38, 24);
		break;
	case ToolIcon::Select:
		painter.setPen(QPen(QColor(Qt::black), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		painter.setBrush(Qt::white);
		painter.drawPolygon(QPolygonF({ {13, 5}, {13, 37}, {20.5, 30}, {26, 42}, {31.5, 39.5}, {26, 28}, {36, 28} }));
		break;
	case ToolIcon::Start:
		painter.drawPolygon(QPolygonF({ {24, 6}, {42, 38}, {6, 38} }));
		break;
	case ToolIcon::Control:
		painter.drawEllipse(QRectF(7, 7, 34, 34));
		break;
	case ToolIcon::Finish:
		painter.drawEllipse(QRectF(5, 5, 38, 38));
		painter.drawEllipse(QRectF(13, 13, 22, 22));
		break;
	case ToolIcon::Description:
		painter.setPen(QPen(purple, 3));
		painter.drawRect(8, 6, 32, 36);
		painter.drawLine(8, 18, 40, 18);
		painter.drawLine(8, 30, 40, 30);
		painter.drawLine(19, 18, 19, 42);
		painter.drawLine(30, 18, 30, 42);
		break;
	case ToolIcon::Special:
		painter.drawArc(QRectF(-4, 8, 22, 32), -70 * 16, 140 * 16);
		painter.drawArc(QRectF(30, 8, 22, 32), 110 * 16, 140 * 16);
		break;
	}
	return QIcon(pixmap);
}


QTreeWidget* makeTable(const QStringList& headers, const std::vector<QStringList>& rows)
{
	auto* table = new QTreeWidget();
	table->setHeaderLabels(headers);
	table->setRootIsDecorated(false);
	table->setAlternatingRowColors(true);
	for (auto const& row : rows)
		table->addTopLevelItem(new QTreeWidgetItem(row));
	for (int i = 0; i < table->columnCount(); ++i)
		table->resizeColumnToContents(i);
	return table;
}

}  // namespace


// static
QByteArray MapCourseFeature::tableToCsv(const QTreeWidget& table)
{
	auto const quoted = [](QString text) {
		text.replace(QLatin1Char('"'), QLatin1String("\"\""));
		return QString(QLatin1Char('"') + text + QLatin1Char('"'));
	};
	QStringList lines;
	auto const add_line = [&](const QTreeWidgetItem& item) {
		QStringList fields;
		for (int i = 0; i < table.columnCount(); ++i)
			fields.push_back(quoted(item.text(i)));
		lines.push_back(fields.join(QLatin1Char(';')));
	};
	add_line(*table.headerItem());
	for (int i = 0; i < table.topLevelItemCount(); ++i)
		add_line(*table.topLevelItem(i));
	return QByteArray("\xEF\xBB\xBF") + lines.join(QLatin1String("\r\n")).toUtf8() + "\r\n";
}


MapCourseFeature::MapCourseFeature(MapEditorController& controller)
: QObject{nullptr}
, controller{controller}
{
	window_action = new QAction(tr("Control description window"), this);
	window_action->setCheckable(true);
	window_action->setMenuRole(QAction::NoRole);
	connect(window_action, &QAction::triggered, this, &MapCourseFeature::showWindow);
	
	auto const make_action = [this](const QString& text, void (MapCourseFeature::*slot)()) {
		auto* action = new QAction(text, this);
		action->setMenuRole(QAction::NoRole);
		connect(action, &QAction::triggered, this, slot);
		return action;
	};
	event_action = make_action(tr("New course setting..."), &MapCourseFeature::editEvent);
	add_action = make_action(tr("Add course..."), &MapCourseFeature::addCourse);
	add_action->setIcon(toolIcon(ToolIcon::Add));
	course_actions.push_back(make_action(tr("Course properties..."), &MapCourseFeature::editCourse));
	course_actions.push_back(make_action(tr("Duplicate course"), &MapCourseFeature::duplicateCourse));
	for (auto offset : { -1, 1 })
	{
		auto* action = new QAction(offset < 0 ? tr("Move course to the left") : tr("Move course to the right"), this);
		action->setMenuRole(QAction::NoRole);
		connect(action, &QAction::triggered, this, [this, offset]() { moveCourse(offset); });
		course_actions.push_back(action);
	}
	course_actions.push_back(make_action(tr("Delete course"), &MapCourseFeature::deleteCourse));
	
	auto const add_tool = [this](const QString& text, const QString& tip, CourseTool::Mode mode, ToolIcon icon) {
		auto* action = new MapEditorToolAction(toolIcon(icon), text, this);
		action->setStatusTip(tip);
		action->setToolTip(tip);
		connect(action, &MapEditorToolAction::activated, this, [this, mode, action]() { setTool(mode, action); });
		tool_actions.push_back(action);
	};
	add_tool(tr("Select"), tr("Select and move controls, bend legs."), CourseTool::Select, ToolIcon::Select);
	add_tool(tr("Start"), tr("Place a start, or move controls."), CourseTool::PlaceStart, ToolIcon::Start);
	add_tool(tr("Control"), tr("Place controls, or add existing controls to the course."), CourseTool::PlaceControl, ToolIcon::Control);
	add_tool(tr("Finish"), tr("Place a finish, or move controls."), CourseTool::PlaceFinish, ToolIcon::Finish);
	add_tool(tr("Description"), tr("Place the control description of the course."), CourseTool::PlaceDescription, ToolIcon::Description);
	
	special_menu = new QMenu();
	special_menu->menuAction()->setText(tr("More symbols"));
	special_menu->menuAction()->setMenuRole(QAction::NoRole);
	special_menu->menuAction()->setIcon(toolIcon(ToolIcon::Special));
	connect(special_menu, &QMenu::aboutToShow, this, &MapCourseFeature::createSpecialActions);
	
	exchange_action = make_action(tr("Map exchange at this control"), &MapCourseFeature::toggleExchange);
	exchange_action->setCheckable(true);
	delete_action = make_action(tr("Remove from the course"), &MapCourseFeature::deleteSelected);
	unused_action = make_action(tr("Delete unused controls..."), &MapCourseFeature::deleteUnusedControls);
	
	auto const add_output = [this, make_action](const QString& text, void (MapCourseFeature::*slot)()) {
		output_actions.push_back(make_action(text, slot));
	};
#ifdef QT_PRINTSUPPORT_LIB
	add_output(tr("Print control descriptions, or save as PDF..."), &MapCourseFeature::printDescriptions);
#endif
	add_output(tr("Export courses as PDF files..."), &MapCourseFeature::exportPdfFiles);
	add_output(tr("Export IOF XML 3.0..."), &MapCourseFeature::exportIofXml);
	add_output(tr("Statistics..."), &MapCourseFeature::showStatistics);
	add_output(tr("Relay teams..."), &MapCourseFeature::showRelayTeams);
	
	connect(controller.getMap(), &Map::courseSettingChanged, this, &MapCourseFeature::updateState);
	updateState();
}


MapCourseFeature::~MapCourseFeature()
{
	delete course_bar;
	delete dock_widget;
	delete special_menu;
}


void MapCourseFeature::addActions(QMenu& menu)
{
	menu.addAction(event_action);
	menu.addAction(window_action);
	menu.addSeparator();
	menu.addAction(add_action);
	for (auto* action : course_actions)
		menu.addAction(action);
	menu.addSeparator();
	for (auto* action : tool_actions)
		menu.addAction(action);
	menu.addMenu(special_menu);
	menu.addSeparator();
	menu.addAction(exchange_action);
	menu.addAction(delete_action);
	menu.addAction(unused_action);
	menu.addSeparator();
	for (auto* action : output_actions)
		menu.addAction(action);
}


void MapCourseFeature::addCourseBar(QVBoxLayout& layout)
{
	auto actions = tool_actions;
	actions.push_back(special_menu->menuAction());
	course_bar = new CourseBar(*controller.getMap(), actions, add_action, course_actions, layout.parentWidget());
	layout.insertWidget(0, course_bar);
	connect(course_bar, &CourseBar::courseActivated, this, &MapCourseFeature::editCourse);
	if (active)
		showWindow(true);
}


CourseWidget* MapCourseFeature::courseWidget()
{
	if (!dock_widget)
	{
		auto* window = controller.getWindow();
		dock_widget = new EditorDockWidget(tr("Control description"), window_action, &controller, window);
		course_widget = new CourseWidget(*controller.getMap(), { exchange_action, delete_action }, output_actions);
		dock_widget->setWidget(course_widget);
		dock_widget->setObjectName(QString::fromLatin1("Control description dock widget"));
		if (!window->restoreDockWidget(dock_widget))
			window->addDockWidget(Qt::LeftDockWidgetArea, dock_widget, Qt::Vertical);
		dock_widget->setVisible(false);
	}
	return course_widget;
}


void MapCourseFeature::showWindow(bool visible)
{
	courseWidget();
	window_action->setChecked(visible);
	dock_widget->setVisible(visible);
}


void MapCourseFeature::setTool(CourseTool::Mode mode, QAction* action, const QString& symbol)
{
	auto* map = controller.getMap();
	auto view = map->courseView();
	if (!view.visible)
	{
		view.visible = true;
		map->setCourseView(view);
	}
	auto* tool = new CourseTool(&controller, action, mode, symbol);
	// The tool must not be replaced while it is handling an event.
	connect(tool, &CourseTool::placed, this, &MapCourseFeature::nextTool, Qt::QueuedConnection);
	controller.setTool(tool);
}


void MapCourseFeature::nextTool(int mode)
{
	if (sender() != controller.getTool())
		return;
	auto const next = mode == CourseTool::PlaceStart ? CourseTool::PlaceControl : CourseTool::Select;
	setTool(next, tool_actions[std::size_t(next)]);
}


void MapCourseFeature::createSpecialActions()
{
	if (!special_menu->actions().empty())
		return;
	auto& layer = controller.getMap()->courseLayer();
	for (auto const& number : CourseLayer::specialSymbols())
	{
		auto const* symbol = layer.symbol(number);
		if (!symbol)
			continue;
		auto const icon = QIcon(QPixmap::fromImage(symbol->createIcon(layer.map(), 24, true)));
		auto* action = new MapEditorToolAction(icon, layer.map().translate(symbol->getName()), this);
		connect(action, &MapEditorToolAction::activated, this, [this, action, number]() { setTool(CourseTool::PlaceSpecial, action, number); });
		special_menu->addAction(action);
	}
}


int MapCourseFeature::currentCourse() const
{
	auto const index = controller.getMap()->courseView().course;
	return index >= 0 && std::size_t(index) < controller.getMap()->courseSetting().courses.size() ? index : -1;
}


void MapCourseFeature::updateState()
{
	auto const& setting = controller.getMap()->courseSetting();
	auto const& view = controller.getMap()->courseView();
	auto const was_active = active;
	active = !setting.empty();
	auto const course = currentCourse();
	
	event_action->setText(active ? tr("Event properties...") : tr("New course setting..."));
	window_action->setEnabled(active);
	add_action->setEnabled(active);
	for (auto* action : course_actions)
		action->setEnabled(course >= 0);
	course_actions[2]->setEnabled(course > 0);
	course_actions[3]->setEnabled(course >= 0 && std::size_t(course) + 1 < setting.courses.size());
	for (auto* action : tool_actions)
		action->setEnabled(active);
	tool_actions[CourseTool::PlaceDescription]->setEnabled(course >= 0);
	special_menu->menuAction()->setEnabled(active);
	for (auto* action : output_actions)
		action->setEnabled(!setting.courses.empty());
	unused_action->setEnabled(!setting.courses.empty() && !setting.unusedControls().isEmpty());
	
	auto can_exchange = false;
	auto has_exchange = false;
	if (course >= 0 && view.selection == CourseView::ItemSelected && view.selected >= 0)
	{
		auto const sequence = CourseSequence::parse(setting.courses[std::size_t(course)].sequence);
		auto const items = sequence.items(qBound(0, view.variation, sequence.numVariations() - 1));
		if (std::size_t(view.selected) < items.size())
		{
			auto const& item = items[std::size_t(view.selected)];
			auto const* control = setting.findControl(item.code);
			can_exchange = control && control->type == CourseControl::Control;
			has_exchange = item.exchange;
		}
	}
	exchange_action->setEnabled(can_exchange);
	exchange_action->setChecked(has_exchange);
	delete_action->setEnabled(view.selection != CourseView::NoSelection);
	delete_action->setText(view.selection == CourseView::ItemSelected ? tr("Remove from the course")
	                       : view.selection == CourseView::LegSelected ? tr("Remove bends")
	                       : tr("Delete"));
	
	// Without a bar there is no user interface to update.
	if (!course_bar || active == was_active)
		return;
	showWindow(active);
	if (!active)
	{
		QTimer::singleShot(0, this, [this]() {
			if (!active && qobject_cast<CourseTool*>(controller.getTool()))
				controller.setEditTool();
		});
	}
}


void MapCourseFeature::changeCourses(const CourseSetting& setting, int course)
{
	auto* map = controller.getMap();
	map->changeCourseSetting(setting);
	CourseView view;
	view.show_description = map->courseView().show_description;
	view.course = course;
	map->setCourseView(view);
}


void MapCourseFeature::editEvent()
{
	auto* map = controller.getMap();
	auto const num_courses = map->courseSetting().courses.size();
	CourseEventDialog dialog(map->courseSetting(), controller.getWindow());
	if (dialog.exec() != QDialog::Accepted)
		return;
	auto const was_active = active;
	// Display the first new course.
	auto const has_new_course = dialog.setting().courses.size() > num_courses;
	changeCourses(dialog.setting(), has_new_course ? int(num_courses) : currentCourse());
	if (!was_active && active)
		tool_actions[CourseTool::PlaceStart]->trigger();
}


void MapCourseFeature::addCourse()
{
	CoursePropertiesDialog dialog(controller.getMap()->courseSetting(), -1, controller.getWindow());
	if (dialog.exec() != QDialog::Accepted)
		return;
	changeCourses(dialog.setting(), dialog.index());
	// The course has already got a start if there is one on the map.
	auto const& setting = controller.getMap()->courseSetting();
	auto const has_start = std::any_of(begin(setting.controls), end(setting.controls), [](const CourseControl& control) { return control.type == CourseControl::Start; });
	tool_actions[has_start ? CourseTool::PlaceControl : CourseTool::PlaceStart]->trigger();
}


void MapCourseFeature::editCourse()
{
	auto const course = currentCourse();
	if (course < 0)
		return;
	CoursePropertiesDialog dialog(controller.getMap()->courseSetting(), course, controller.getWindow());
	if (dialog.exec() == QDialog::Accepted)
		controller.getMap()->changeCourseSetting(dialog.setting());
}


void MapCourseFeature::duplicateCourse()
{
	auto const course = currentCourse();
	if (course < 0)
		return;
	auto setting = controller.getMap()->courseSetting();
	setting.duplicateCourse(std::size_t(course));
	changeCourses(setting, course + 1);
}


void MapCourseFeature::deleteCourse()
{
	auto const course = currentCourse();
	if (course < 0)
		return;
	// This can be undone, and the controls are kept.
	auto setting = controller.getMap()->courseSetting();
	setting.removeCourse(std::size_t(course));
	changeCourses(setting, qMin(course, int(setting.courses.size()) - 1));
}


void MapCourseFeature::moveCourse(int offset)
{
	auto const course = currentCourse();
	auto setting = controller.getMap()->courseSetting();
	auto const target = course + offset;
	if (course < 0 || target < 0 || std::size_t(target) >= setting.courses.size())
		return;
	std::swap(setting.courses[std::size_t(course)], setting.courses[std::size_t(target)]);
	changeCourses(setting, target);
}


void MapCourseFeature::toggleExchange()
{
	auto* map = controller.getMap();
	auto const course = currentCourse();
	auto const& view = map->courseView();
	if (course < 0 || view.selection != CourseView::ItemSelected || view.selected < 0)
		return;
	auto setting = map->courseSetting();
	auto const sequence = CourseSequence::parse(setting.courses[std::size_t(course)].sequence);
	auto const items = sequence.items(qBound(0, view.variation, sequence.numVariations() - 1));
	if (std::size_t(view.selected) >= items.size())
		return;
	auto const& item = items[std::size_t(view.selected)];
	setting.setExchange(std::size_t(course), item.position, !item.exchange);
	map->changeCourseSetting(setting);
}


void MapCourseFeature::deleteSelected()
{
	CourseTool::deleteSelected(*controller.getMap());
}


void MapCourseFeature::deleteUnusedControls()
{
	auto setting = controller.getMap()->courseSetting();
	auto const codes = setting.unusedControls();
	if (codes.isEmpty()
	    || QMessageBox::question(controller.getWindow(), tr("Delete unused controls"),
	                             tr("Delete these controls, which are not part of any course?\n%1").arg(codes.join(QLatin1String(", ")))) != QMessageBox::Yes)
		return;
	for (auto const& code : codes)
		setting.removeControl(code);
	changeCourses(setting, currentCourse());
}


void MapCourseFeature::printDescriptions()
{
#ifdef QT_PRINTSUPPORT_LIB
	auto* window = controller.getWindow();
	CourseDescriptionDialog dialog(*controller.getMap(), window->currentPath(), window);
	dialog.exec();
#endif
}


bool MapCourseFeature::checkCourses()
{
	auto const error = CourseDataExport(*controller.getMap()).check();
	if (error.isEmpty())
		return true;
	QMessageBox::warning(controller.getWindow(), tr("Error"), error);
	return false;
}


void MapCourseFeature::exportIofXml()
{
	if (!checkCourses())
		return;
	auto* window = controller.getWindow();
	auto* map = controller.getMap();
	if (map->getGeoreferencing().getState() != Georeferencing::Geospatial)
		QMessageBox::information(window, tr("Export IOF XML 3.0"), tr("The map is not georeferenced. The file will not contain the positions of the controls."));
	
	auto const map_info = QFileInfo(window->currentPath());
	auto const suggestion = map_info.absoluteDir().filePath(map_info.completeBaseName() + QLatin1String("-courses.xml"));
	auto path = FileDialog::getSaveFileName(window, tr("Export IOF XML 3.0"), suggestion, tr("IOF XML 3.0") + QLatin1String(" (*.xml)"));
	if (path.isEmpty())
		return;
	if (!path.endsWith(QLatin1String(".xml"), Qt::CaseInsensitive))
		path += QLatin1String(".xml");
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || !CourseDataExport(*map).writeIofXml(file) || !file.commit())
		QMessageBox::warning(window, tr("Error"), tr("Cannot save file\n%1:\n%2").arg(path, file.errorString()));
	else
		window->showStatusBarMessage(tr("Exported successfully to %1").arg(path), 4000);
}


// static
QStringList MapCourseFeature::pdfNames(const Map& map)
{
	QStringList names;
	for (auto const& page : coursePages(map.courseSetting()))
		names.push_back(page.file_name);
	return names;
}


// static
bool MapCourseFeature::exceedsPrintArea(Map& map)
{
#ifdef QT_PRINTSUPPORT_LIB
	auto const print_area = map.printerConfig().print_area;
	auto const original_view = map.courseView();
	auto const pages = coursePages(map.courseSetting());
	auto const result = std::any_of(begin(pages), end(pages), [&](const CoursePage& page) {
		map.setCourseView(page.view);
		return !print_area.contains(map.courseLayer().map().calculateExtent());
	});
	map.setCourseView(original_view);
	return result;
#else
	Q_UNUSED(map)
	return false;
#endif
}


// static
QStringList MapCourseFeature::exportPdfs(Map& map, const MapView* view, const QString& directory, const std::function<bool (double)>& progress, QString* error)
{
	QStringList files;
#ifdef QT_PRINTSUPPORT_LIB
	auto const original_view = map.courseView();
	auto const pages = coursePages(map.courseSetting());
	for (std::size_t i = 0; i < pages.size(); ++i)
	{
		if (progress && !progress(double(i) / pages.size()))
			break;
		
		map.setCourseView(pages[i].view);
		auto const path = QDir(directory).filePath(pages[i].file_name);
		MapPrinter map_printer(map, view);
		map_printer.setTarget(MapPrinter::pdfTarget());
		auto printer = map_printer.makePrinter();
		if (printer)
		{
			printer->setOutputFormat(QPrinter::PdfFormat);
			printer->setDocName(QFileInfo(path).completeBaseName());
			printer->setOutputFileName(path);
		}
		if (!printer || !map_printer.printMap(printer.get()))
		{
			*error = tr("Cannot save file\n%1").arg(path);
			break;
		}
		files.push_back(path);
	}
	map.setCourseView(original_view);
#else
	Q_UNUSED(map) Q_UNUSED(view) Q_UNUSED(directory) Q_UNUSED(progress)
	*error = tr("This program is built without support for printing.");
#endif
	return files;
}


void MapCourseFeature::exportPdfFiles()
{
	if (!checkCourses())
		return;
	auto* window = controller.getWindow();
	auto* map = controller.getMap();
	if (exceedsPrintArea(*map)
	    && QMessageBox::question(window, tr("Export courses"),
	                             tr("Some controls or control descriptions are outside of the print area. "
	                                "The print area can be changed in the print dialog. Export anyway?")) != QMessageBox::Yes)
		return;
	
	auto const names = pdfNames(*map);
	auto const map_path = window->currentPath();
	auto const directory = QFileDialog::getExistingDirectory(
	                           window, tr("Select the folder for %n PDF file(s)", nullptr, names.size()),
	                           map_path.isEmpty() ? QDir::homePath() : QFileInfo(map_path).absolutePath());
	if (directory.isEmpty())
		return;
	auto const num_existing = int(std::count_if(names.begin(), names.end(), [&directory](const QString& name) { return QDir(directory).exists(name); }));
	if (num_existing > 0
	    && QMessageBox::question(window, tr("Export courses"), tr("%n file(s) already exist. Replace?", nullptr, num_existing)) != QMessageBox::Yes)
		return;
	
	QProgressDialog dialog(tr("Exporting the courses..."), tr("Cancel"), 0, 100, window);
	dialog.setWindowModality(Qt::WindowModal);
	auto const progress = [&dialog](double value) {
		dialog.setValue(qBound(0, qRound(99 * value), 99));
		QCoreApplication::processEvents();
		return !dialog.wasCanceled();
	};
	QString error;
	auto const files = exportPdfs(*map, controller.getMainWidget()->getMapView(), directory, progress, &error);
	dialog.reset();
	if (!error.isEmpty())
		QMessageBox::warning(window, tr("Error"), error);
	else
		window->showStatusBarMessage(tr("%n PDF file(s) created.", nullptr, files.size()), 4000);
}


void MapCourseFeature::showStatistics()
{
	if (!checkCourses())
		return;
	CourseDataExport course_export(*controller.getMap());
	auto const locale = QLocale();
	std::vector<QStringList> course_rows;
	for (auto const& item : course_export.statistics())
		course_rows.push_back({item.name, locale.toString(item.num_controls), locale.toString(0.001 * item.length, 'f', 2), locale.toString(item.climb)});
	std::vector<QStringList> control_rows;
	for (auto const& item : course_export.controlUsage())
		control_rows.push_back({item.code, locale.toString(item.courses.size()), item.courses.join(QLatin1String(", "))});
	
	auto* window = controller.getWindow();
	QDialog dialog(window, Qt::WindowSystemMenuHint | Qt::WindowTitleHint);
	dialog.setWindowTitle(tr("Course statistics"));
	auto* tabs = new QTabWidget();
	tabs->addTab(makeTable({tr("Course"), tr("Controls"), tr("Length (km)"), tr("Climb (m)")}, course_rows), tr("Courses"));
	tabs->addTab(makeTable({tr("Control"), tr("Number of courses"), tr("Courses")}, control_rows), tr("Controls"));
	auto* button_box = new QDialogButtonBox(QDialogButtonBox::Close);
	auto* save_button = button_box->addButton(tr("Save as CSV..."), QDialogButtonBox::ActionRole);
	connect(button_box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	connect(save_button, &QAbstractButton::clicked, &dialog, [&]() {
		auto const path = FileDialog::getSaveFileName(&dialog, tr("Save as CSV..."), QStringLiteral("statistics.csv"), QStringLiteral("CSV (*.csv)"));
		if (path.isEmpty())
			return;
		QSaveFile file(path);
		auto const data = tableToCsv(*static_cast<QTreeWidget*>(tabs->currentWidget()));
		if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
			QMessageBox::warning(&dialog, tr("Error"), tr("Cannot save file\n%1:\n%2").arg(path, file.errorString()));
	});
	auto* layout = new QVBoxLayout(&dialog);
	layout->addWidget(tabs);
	layout->addWidget(button_box);
	dialog.resize(500, 400);
	dialog.exec();
}


void MapCourseFeature::showRelayTeams()
{
	auto* window = controller.getWindow();
	auto* map = controller.getMap();
	auto const index = map->courseView().course;
	if (index < 0 || std::size_t(index) >= map->courseSetting().courses.size())
	{
		QMessageBox::information(window, tr("Relay teams"), tr("Select a course with forks first, for example \"S1 (31 | 32) 33 F1\"."));
		return;
	}
	if (!checkCourses())
		return;
	
	auto course = map->courseSetting().courses[std::size_t(index)];
	auto const original = course;
	QDialog dialog(window, Qt::WindowSystemMenuHint | Qt::WindowTitleHint);
	dialog.setWindowTitle(tr("Relay teams"));
	auto* teams_edit = new QSpinBox();
	teams_edit->setRange(0, 9999);
	teams_edit->setValue(course.num_teams);
	auto* runners_edit = new QSpinBox();
	runners_edit->setRange(0, 100);
	runners_edit->setValue(course.num_runners);
	auto* message = new QLabel();
	message->setWordWrap(true);
	auto* table = makeTable({tr("Team"), tr("Runner"), tr("Course"), tr("Controls")}, {});
	auto* button_box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	auto* save_button = button_box->addButton(tr("Save as CSV..."), QDialogButtonBox::ActionRole);
	
	auto const update = [&]() {
		course.num_teams = teams_edit->value();
		course.num_runners = runners_edit->value();
		QString error;
		auto const rows = CourseDataExport::relayRows(course, &error);
		QList<QTreeWidgetItem*> items;
		for (auto const& row : rows)
			items.push_back(new QTreeWidgetItem(QStringList{ QString::number(row.team), QString::number(row.runner), row.course, row.codes.join(QLatin1Char(' ')) }));
		table->clear();
		table->addTopLevelItems(items);
		for (int i = 0; i < table->columnCount(); ++i)
			table->resizeColumnToContents(i);
		message->setText(error);
		button_box->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
		save_button->setEnabled(!rows.empty());
	};
	update();
	connect(teams_edit, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, update);
	connect(runners_edit, QOverload<int>::of(&QSpinBox::valueChanged), &dialog, update);
	connect(button_box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(button_box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	connect(save_button, &QAbstractButton::clicked, &dialog, [&]() {
		auto const path = FileDialog::getSaveFileName(&dialog, tr("Save as CSV..."), QStringLiteral("relay.csv"), QStringLiteral("CSV (*.csv)"));
		if (path.isEmpty())
			return;
		QSaveFile file(path);
		auto const data = tableToCsv(*table);
		if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
			QMessageBox::warning(&dialog, tr("Error"), tr("Cannot save file\n%1:\n%2").arg(path, file.errorString()));
	});
	
	auto* form = new QFormLayout();
	form->addRow(tr("Number of teams:"), teams_edit);
	form->addRow(tr("Runners per team:"), runners_edit);
	auto* layout = new QVBoxLayout(&dialog);
	layout->addLayout(form);
	layout->addWidget(message);
	layout->addWidget(table, 1);
	layout->addWidget(button_box);
	dialog.resize(500, 450);
	if (dialog.exec() == QDialog::Accepted
	    && (course.num_teams != original.num_teams || course.num_runners != original.num_runners))
	{
		auto setting = map->courseSetting();
		setting.courses[std::size_t(index)] = course;
		map->changeCourseSetting(setting);
	}
}


}  // namespace OpenOrienteering
