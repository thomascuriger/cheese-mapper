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

#include <Qt>
#include <QtGlobal>
#include <QAbstractButton>
#include <QAction>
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
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QTabWidget>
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
#include "fileformats/course_data_export.h"
#include "gui/file_dialog.h"
#include "gui/main_window.h"
#include "gui/util_gui.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_editor_p.h"
#include "gui/map/map_widget.h"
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
	window_action = new QAction(tr("Course window"), this);
	window_action->setCheckable(true);
	window_action->setMenuRole(QAction::NoRole);
	connect(window_action, &QAction::triggered, this, &MapCourseFeature::showWindow);
	
	auto const add_tool = [this](const QString& text, const QString& tip, CourseTool::Mode mode) {
		auto* action = new MapEditorToolAction(QIcon{}, text, this);
		action->setStatusTip(tip);
		connect(action, &MapEditorToolAction::activated, this, [this, mode, action]() { setTool(mode, action); });
		tool_actions.push_back(action);
	};
	add_tool(tr("Start"), tr("Place a start, or move controls."), CourseTool::PlaceStart);
	add_tool(tr("Control"), tr("Place controls, or add existing controls to the course."), CourseTool::PlaceControl);
	add_tool(tr("Finish"), tr("Place a finish, or move controls."), CourseTool::PlaceFinish);
	add_tool(tr("Description"), tr("Place the control description of the course."), CourseTool::PlaceDescription);
	
	auto const add_output = [this](const QString& text, void (MapCourseFeature::*slot)()) {
		auto* action = new QAction(text, this);
		action->setMenuRole(QAction::NoRole);
		connect(action, &QAction::triggered, this, slot);
		output_actions.push_back(action);
	};
	add_output(tr("Export courses as PDF files..."), &MapCourseFeature::exportPdfFiles);
	add_output(tr("Export IOF XML 3.0..."), &MapCourseFeature::exportIofXml);
	add_output(tr("Statistics..."), &MapCourseFeature::showStatistics);
	add_output(tr("Relay teams..."), &MapCourseFeature::showRelayTeams);
}


MapCourseFeature::~MapCourseFeature()
{
	delete dock_widget;
}


void MapCourseFeature::addActions(QMenu& menu)
{
	menu.addAction(window_action);
	menu.addSeparator();
	for (auto* action : tool_actions)
		menu.addAction(action);
	menu.addSeparator();
	for (auto* action : output_actions)
		menu.addAction(action);
}


CourseWidget* MapCourseFeature::courseWidget()
{
	if (!dock_widget)
	{
		auto* window = controller.getWindow();
		dock_widget = new EditorDockWidget(tr("Courses"), window_action, &controller, window);
		course_widget = new CourseWidget(*controller.getMap(), tool_actions, output_actions);
		dock_widget->setWidget(course_widget);
		dock_widget->setObjectName(QString::fromLatin1("Course dock widget"));
		if (!window->restoreDockWidget(dock_widget))
			window->addDockWidget(Qt::RightDockWidgetArea, dock_widget, Qt::Vertical);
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


void MapCourseFeature::setTool(CourseTool::Mode mode, QAction* action)
{
	showWindow(true);
	auto* map = controller.getMap();
	auto view = map->courseView();
	if (!view.visible)
	{
		view.visible = true;
		map->setCourseView(view);
	}
	controller.setTool(new CourseTool(&controller, action, mode));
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
