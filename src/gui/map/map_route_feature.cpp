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

#include "map_route_feature.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#include <Qt>
#include <QAbstractButton>
#include <QAction>
#include <QBrush>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLatin1Char>
#include <QLatin1String>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include "core/courses/course_layer.h"
#include "core/courses/course_setting.h"
#include "core/map.h"
#include "gui/file_dialog.h"
#include "gui/main_window.h"
#include "gui/util_gui.h"
#include "gui/map/map_course_feature.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_widget.h"
#include "util/util.h"

#ifdef MAPPER_USE_GDAL
#include "gdal/raster_tools.h"
#endif


namespace OpenOrienteering {

MapRouteFeature::MapRouteFeature(MapEditorController& controller)
: QObject{nullptr}
, controller{controller}
{
	show_action = new QAction(tr("Route analysis..."), this);
	show_action->setMenuRole(QAction::NoRole);
	show_action->setStatusTip(tr("Find the fastest routes for each leg of the course."));
	connect(show_action, &QAction::triggered, this, &MapRouteFeature::showDialog);
}

MapRouteFeature::~MapRouteFeature()
{
	delete dialog;
}


// static
QString MapRouteFeature::formatTime(double seconds)
{
	if (!std::isfinite(seconds))
		return QStringLiteral("-");
	auto const total = qRound(seconds);
	return QString::fromLatin1("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}


// static
std::vector<MapRouteFeature::Leg> MapRouteFeature::analyze(
        const Map& map, const RouteOptions& options, const QString& terrain_path,
        const std::function<bool (double)>& progress, QString* error)
{
	std::vector<Leg> legs;
	auto const& setting = map.courseSetting();
	auto const& view = map.courseView();
	if (view.course < 0 || std::size_t(view.course) >= setting.courses.size())
	{
		*error = tr("Select a course in the course window first.");
		return legs;
	}
	auto const& course = setting.courses[std::size_t(view.course)];
	auto const missing = setting.missingCodes(course);
	if (!missing.isEmpty())
	{
		*error = tr("Unknown controls: %1").arg(missing.join(QLatin1String(", ")));
		return legs;
	}
	auto const sequence = CourseSequence::parse(course.sequence, error);
	if (!error->isEmpty())
		return legs;
	auto const items = sequence.empty() ? std::vector<CourseItem>{} : sequence.items(qBound(0, view.variation, sequence.numVariations() - 1));
	if (items.size() < 2)
	{
		*error = tr("The course needs at least two controls.");
		return legs;
	}
	
	for (std::size_t i = 1; i < items.size(); ++i)
	{
		auto const* from = setting.findControl(items[i - 1].code);
		auto const* to = setting.findControl(items[i].code);
		legs.push_back({ QString(from->code + QLatin1String(" - ") + to->code), MapCoordF(from->position), MapCoordF(to->position), {} });
	}
	
	// Each leg gets its own raster, so that short legs have got a high resolution.
	for (std::size_t i = 0; i < legs.size(); ++i)
	{
		auto& leg = legs[i];
		auto const report = [&](double part) { return !progress || progress((double(i) + part) / double(legs.size())); };
		if (!report(0))
			return {};
		// The fastest route may lead around obstacles.
		auto const margin = std::max(30.0, 0.6 * leg.from.distanceTo(leg.to));
		auto extent = QRectF(leg.from, leg.to).normalized().adjusted(-margin, -margin, margin, margin);
		RouteFinder finder(map, extent, options);
#ifdef MAPPER_USE_GDAL
		if (!terrain_path.isEmpty())
		{
			auto elevations = RasterTools::sampleElevations(terrain_path, map.getGeoreferencing(), finder.extent(), finder.size(), error);
			if (elevations.empty())
				return {};
			finder.setElevations(std::move(elevations));
		}
#else
		Q_UNUSED(terrain_path)
#endif
		auto canceled = false;
		leg.routes = finder.findRoutes(leg.from, leg.to, [&]() {
			canceled = canceled || !report(0.5);
			return canceled;
		});
		if (canceled)
			return {};
	}
	return legs;
}


// static
void MapRouteFeature::displayRoutes(Map& map, const std::vector<Leg>& legs)
{
	auto view = map.courseView();
	if (legs.empty() && view.routes.empty())
		return;
	view.routes.clear();
	for (auto const& leg : legs)
	{
		for (std::size_t i = 0; i < leg.routes.size(); ++i)
		{
			MapCoordVector coords;
			for (auto const& point : leg.routes[i].points)
				coords.push_back(MapCoord(point));
			view.routes.push_back({ std::move(coords), int(i) });
		}
	}
	map.setCourseView(view);
}


void MapRouteFeature::showDialog()
{
	if (!dialog)
	{
		dialog = new QDialog(controller.getWindow());
		dialog->setWindowTitle(tr("Route analysis"));
		QSettings settings;
		settings.beginGroup(QStringLiteral("RouteAnalysis"));
		auto const defaults = RouteOptions{};
		
		pace_edit = Util::SpinBox::create(1, 2.0, 20.0, tr("min/km"), 0.5);
		pace_edit->setValue(settings.value(QStringLiteral("pace"), defaults.pace / 60).toDouble());
		climb_edit = Util::SpinBox::create(0, 0.0, 50.0, tr("m", "meters"), 1.0);
		climb_edit->setValue(settings.value(QStringLiteral("climb"), defaults.climb_factor).toDouble());
		climb_edit->setToolTip(tr("The horizontal distance which takes the same time as a climb of 1 m"));
		routes_edit = new QSpinBox();
		routes_edit->setRange(1, 5);
		routes_edit->setValue(settings.value(QStringLiteral("routes"), defaults.num_routes).toInt());
		terrain_edit = new QLineEdit();
		terrain_edit->setPlaceholderText(tr("None. Climb is not considered."));
		terrain_edit->setClearButtonEnabled(true);
		auto* terrain_button = new QToolButton();
		terrain_button->setText(QStringLiteral("..."));
		auto* terrain_layout = new QHBoxLayout();
		terrain_layout->addWidget(terrain_edit);
		terrain_layout->addWidget(terrain_button);
		
		list = new QTreeWidget();
		list->setHeaderLabels({tr("Leg"), tr("Time"), tr("Difference"), tr("Length (m)"), tr("Climb (m)")});
		summary = new QLabel(tr("The runnability is taken from the symbols of ISOM 2017-2 and ISSprOM 2019. The results are estimates."));
		summary->setWordWrap(true);
		
		auto* button_box = new QDialogButtonBox(QDialogButtonBox::Close);
		auto* calculate_button = button_box->addButton(tr("Calculate"), QDialogButtonBox::ActionRole);
		calculate_button->setDefault(true);
		save_button = button_box->addButton(tr("Save as CSV..."), QDialogButtonBox::ActionRole);
		save_button->setEnabled(false);
		
		auto* form = new QFormLayout();
		form->addRow(tr("Pace on roads:"), pace_edit);
		form->addRow(tr("1 m climb corresponds to:"), climb_edit);
		form->addRow(tr("Maximum routes for each leg:"), routes_edit);
#ifdef MAPPER_USE_GDAL
		form->addRow(tr("Terrain model:"), terrain_layout);
#endif
		auto* layout = new QVBoxLayout(dialog);
		layout->addLayout(form);
		layout->addWidget(list, 1);
		layout->addWidget(summary);
		layout->addWidget(button_box);
#ifndef MAPPER_USE_GDAL
		layout->addLayout(terrain_layout);
		terrain_edit->hide();
		terrain_button->hide();
#endif
		dialog->resize(480, 500);
		
		connect(terrain_button, &QToolButton::clicked, this, &MapRouteFeature::selectTerrainModel);
		connect(calculate_button, &QAbstractButton::clicked, this, &MapRouteFeature::calculate);
		connect(save_button, &QAbstractButton::clicked, this, &MapRouteFeature::saveCsv);
		connect(list, &QTreeWidget::currentItemChanged, this, &MapRouteFeature::showLeg);
		connect(button_box, &QDialogButtonBox::rejected, &*dialog, &QDialog::reject);
		// The routes are only displayed as long as the dialog is open.
		connect(&*dialog, &QDialog::finished, this, [this]() { displayRoutes(*controller.getMap(), {}); });
	}
	else if (!dialog->isVisible())
	{
		displayRoutes(*controller.getMap(), legs);
	}
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
}


void MapRouteFeature::selectTerrainModel()
{
	QSettings settings;
	auto const directory_key = QStringLiteral("terrainModelDirectory");
	auto const path = FileDialog::getOpenFileName(
	                      dialog, tr("Open terrain model"), settings.value(directory_key, QDir::homePath()).toString(),
	                      tr("Terrain models") + QLatin1String(" (*.tif *.tiff *.asc *.xyz *.dem *.hgt *.vrt *.img);;") + tr("All files (*.*)"));
	if (path.isEmpty())
		return;
	settings.setValue(directory_key, QFileInfo(path).absolutePath());
	terrain_edit->setText(path);
}


void MapRouteFeature::calculate()
{
	RouteOptions options;
	options.pace = 60 * pace_edit->value();
	options.climb_factor = climb_edit->value();
	options.num_routes = routes_edit->value();
	QSettings settings;
	settings.beginGroup(QStringLiteral("RouteAnalysis"));
	settings.setValue(QStringLiteral("pace"), pace_edit->value());
	settings.setValue(QStringLiteral("climb"), climb_edit->value());
	settings.setValue(QStringLiteral("routes"), routes_edit->value());
	
	auto* map = controller.getMap();
	QProgressDialog progress_dialog(tr("Analyzing the routes..."), tr("Cancel"), 0, 100, dialog);
	progress_dialog.setWindowModality(Qt::WindowModal);
	progress_dialog.setMinimumDuration(500);
	auto const progress = [&progress_dialog](double value) {
		progress_dialog.setValue(qBound(0, qRound(99 * value), 99));
		QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
		return !progress_dialog.wasCanceled();
	};
	QString error;
	auto new_legs = analyze(*map, options, terrain_edit->text().trimmed(), progress, &error);
	auto const canceled = progress_dialog.wasCanceled();
	progress_dialog.reset();
	if (!error.isEmpty())
		QMessageBox::warning(dialog, tr("Error"), error);
	if (canceled || !error.isEmpty())
		return;
	legs = std::move(new_legs);
	displayRoutes(*map, legs);
	
	auto const locale = QLocale();
	auto total_time = 0.0;
	auto total_length = 0.0;
	auto total_climb = 0.0;
	auto is_complete = true;
	const QSignalBlocker block(list);
	list->clear();
	list->setRootIsDecorated(false);
	for (auto const& leg : legs)
	{
		if (leg.routes.empty())
		{
			is_complete = false;
			list->addTopLevelItem(new QTreeWidgetItem({ leg.name, tr("No route found") }));
			continue;
		}
		auto const& best = leg.routes.front();
		total_time += best.time;
		total_length += best.length;
		total_climb += best.climb;
		for (std::size_t i = 0; i < leg.routes.size(); ++i)
		{
			auto const& route = leg.routes[i];
			auto* item = new QTreeWidgetItem({
			    leg.name, formatTime(route.time),
			    i == 0 ? QString{} : QString(QLatin1Char('+') + formatTime(route.time - best.time)),
			    locale.toString(qRound(route.length)), locale.toString(qRound(route.climb)) });
			item->setForeground(1, QBrush(CourseLayer::routeColor(int(i))));
			list->addTopLevelItem(item);
		}
	}
	for (int i = 0; i < list->columnCount(); ++i)
		list->resizeColumnToContents(i);
	auto text = QString(is_complete
	                 ? tr("Fastest routes: %1 min, %2 km, %3 m climb").arg(formatTime(total_time), locale.toString(0.001 * total_length, 'f', 2), locale.toString(qRound(total_climb)))
	                 : tr("There are legs without route. Check the barriers around the controls."));
	if (!RouteFinder::isSupported(*map))
		text += QLatin1Char('\n') + tr("The symbol set of this map is not for foot orienteering. The results may be wrong.");
	summary->setText(text);
	save_button->setEnabled(true);
}


void MapRouteFeature::showLeg()
{
	auto const index = list->indexOfTopLevelItem(list->currentItem());
	auto row = 0;
	for (auto const& leg : legs)
	{
		row += std::max(1, int(leg.routes.size()));
		if (index >= 0 && index < row)
		{
			QRectF extent;
			rectIncludeSafe(extent, leg.from);
			rectIncludeSafe(extent, leg.to);
			for (auto const& route : leg.routes)
			{
				for (auto const& point : route.points)
					rectIncludeSafe(extent, point);
			}
			controller.getMainWidget()->ensureVisibilityOfRect(extent, MapWidget::DiscreteZoom);
			return;
		}
	}
}


void MapRouteFeature::saveCsv()
{
	auto const path = FileDialog::getSaveFileName(dialog, tr("Save as CSV..."), QStringLiteral("routes.csv"), QStringLiteral("CSV (*.csv)"));
	if (path.isEmpty())
		return;
	QSaveFile file(path);
	auto const data = MapCourseFeature::tableToCsv(*list);
	if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
		QMessageBox::warning(dialog, tr("Error"), tr("Cannot save file\n%1:\n%2").arg(path, file.errorString()));
}


}  // namespace OpenOrienteering
