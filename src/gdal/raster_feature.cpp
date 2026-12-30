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

#include "raster_feature.h"

#include <memory>
#include <utility>
#include <vector>

#include <Qt>
#include <QtGlobal>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLatin1String>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointF>
#include <QProgressDialog>
#include <QRectF>
#include <QSettings>
#include <QSpinBox>
#include <QVariant>

#include "core/georeferencing.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/map_view.h"
#include "core/objects/object.h"
#include "core/symbols/symbol.h"
#include "gui/file_dialog.h"
#include "gui/main_window.h"
#include "gui/util_gui.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_widget.h"
#include "gdal/online_template.h"
#include "gdal/point_cloud.h"
#include "templates/template.h"
#include "undo/object_undo.h"
#include "util/util.h"


namespace OpenOrienteering {

namespace {

enum class Service { Tiles, Wms, Other };

struct Preset
{
	const char* name;
	Service service;
	const char* url;
	const char* layers;
	int max_zoom;
};

// Only services which permit saving sections of the map belong here.
constexpr Preset presets[] = {
    { QT_TRANSLATE_NOOP("OpenOrienteering::RasterFeature", "Switzerland: Aerial images (swisstopo)"), Service::Tiles,
      "https://wmts.geo.admin.ch/1.0.0/ch.swisstopo.swissimage/default/current/3857/{z}/{x}/{y}.jpeg", "", 20 },
    { QT_TRANSLATE_NOOP("OpenOrienteering::RasterFeature", "Switzerland: Terrain hillshade (swisstopo)"), Service::Wms,
      "https://wms.geo.admin.ch/", "ch.swisstopo.swissalti3d-reliefschattierung", 0 },
    { QT_TRANSLATE_NOOP("OpenOrienteering::RasterFeature", "Other: Tiles ({z}/{x}/{y})"), Service::Tiles, "", "", 18 },
    { QT_TRANSLATE_NOOP("OpenOrienteering::RasterFeature", "Other: WMS"), Service::Wms, "", "", 0 },
    { QT_TRANSLATE_NOOP("OpenOrienteering::RasterFeature", "Other: GDAL source, e.g. WMTS:https://..."), Service::Other, "", "", 0 },
};

}  // namespace


RasterFeature::RasterFeature(MapEditorController& controller)
: QObject{nullptr}
, controller{controller}
{
	online_map_action = new QAction(tr("Load online map..."), this);
	online_map_action->setMenuRole(QAction::NoRole);
	online_map_action->setStatusTip(tr("Save a section of an online map or aerial image, and open it as a template."));
	connect(online_map_action, &QAction::triggered, this, &RasterFeature::showOnlineMapDialog);
	
	terrain_action = new QAction(tr("Terrain model..."), this);
	terrain_action->setMenuRole(QAction::NoRole);
	terrain_action->setStatusTip(tr("Create contour lines, hillshade and slope images from a terrain model."));
	connect(terrain_action, &QAction::triggered, this, &RasterFeature::openTerrainModel);
	
	point_cloud_action = new QAction(tr("LiDAR point cloud..."), this);
	point_cloud_action->setMenuRole(QAction::NoRole);
	point_cloud_action->setStatusTip(tr("Create a terrain model and images of cliffs and vegetation from a point cloud."));
	connect(point_cloud_action, &QAction::triggered, this, &RasterFeature::showPointCloudDialog);
}


RasterFeature::~RasterFeature() = default;


// static
QRectF RasterFeature::projectedExtent(const Georeferencing& georef, const QRectF& map_extent)
{
	QRectF extent;
	for (auto const& corner : { map_extent.topLeft(), map_extent.topRight(), map_extent.bottomLeft(), map_extent.bottomRight() })
		rectIncludeSafe(extent, georef.toProjectedCoords(MapCoordF(corner)));
	return extent;
}


bool RasterFeature::ensureGeoreferenced()
{
	if (controller.getMap()->getGeoreferencing().getState() == Georeferencing::Geospatial)
		return true;
	QMessageBox::warning(controller.getWindow(), tr("Error"), tr("The map must be georeferenced. See \"Georeferencing...\" in the map menu."));
	return false;
}


QString RasterFeature::outputPath(const QString& suffix)
{
	return outputPath(suffix, QStringLiteral(".tif"), tr("Save image"), tr("GeoTIFF") + QLatin1String(" (*.tif *.tiff)"));
}

QString RasterFeature::outputPath(const QString& suffix, const QString& extension, const QString& title, const QString& filter)
{
	// Next to the map file, using an unused filename as suggestion
	auto const map_path = controller.getWindow()->currentPath();
	auto const info = QFileInfo(map_path);
	auto const directory = map_path.isEmpty() ? QDir::home() : info.absoluteDir();
	auto const base_name = map_path.isEmpty() ? QStringLiteral("map") : info.completeBaseName();
	auto suggestion = directory.filePath(base_name + QLatin1Char('-') + suffix + extension);
	for (int i = 2; QFileInfo::exists(suggestion); ++i)
		suggestion = directory.filePath(base_name + QLatin1Char('-') + suffix + QLatin1Char('-') + QString::number(i) + extension);
	
	auto path = FileDialog::getSaveFileName(controller.getWindow(), title, suggestion, filter);
	if (!path.isEmpty()
	    && !path.endsWith(extension, Qt::CaseInsensitive)
	    && !path.endsWith(QLatin1String(".tiff"), Qt::CaseInsensitive))
		path += extension;
	return path;
}


bool RasterFeature::run(const QString& label, const std::function<bool (const RasterTools::ProgressFunction&, QString*)>& function)
{
	QProgressDialog dialog(label, tr("Cancel"), 0, 100, controller.getWindow());
	dialog.setWindowModality(Qt::WindowModal);
	dialog.setMinimumDuration(500);
	auto const progress = [&dialog](double value) {
		dialog.setValue(qBound(0, qRound(99 * value), 99));
		QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
		return !dialog.wasCanceled();
	};
	QString error;
	auto const success = function(progress, &error);
	auto const canceled = dialog.wasCanceled();
	dialog.reset();
	if (!success && !canceled)
		QMessageBox::warning(controller.getWindow(), tr("Error"), error);
	return success;
}


void RasterFeature::addTemplate(const QString& path)
{
	auto* map = controller.getMap();
	auto temp = Template::templateForPath(path, map);
	if (!temp || !temp->setupAndLoad(controller.getWindow(), controller.getMainWidget()->getMapView()))
	{
		QMessageBox::warning(controller.getWindow(), tr("Error"), tr("Cannot open template\n%1").arg(path));
		return;
	}
	map->addTemplate(-1, std::move(temp));
	map->setTemplatesDirty();
	controller.hideAllTemplates(false);
	controller.showTemplateWindow(true);
}


void RasterFeature::showOnlineMapDialog()
{
	if (!ensureGeoreferenced())
		return;
	
	auto* window = controller.getWindow();
	auto* map = controller.getMap();
	QSettings settings;
	settings.beginGroup(QStringLiteral("OnlineMap"));
	
	QDialog dialog(window, Qt::WindowSystemMenuHint | Qt::WindowTitleHint);
	dialog.setWindowTitle(tr("Load online map"));
	auto* preset_box = new QComboBox();
	for (auto const& preset : presets)
		preset_box->addItem(tr(preset.name));
	auto* url_edit = new QLineEdit();
	url_edit->setMinimumWidth(400);
	auto* layers_edit = new QLineEdit();
	auto* zoom_edit = new QSpinBox();
	zoom_edit->setRange(1, 24);
	auto* extent_box = new QComboBox();
	extent_box->addItem(tr("Visible section"));
	extent_box->addItem(tr("Whole map"));
	extent_box->addItem(tr("Live display, loads while moving the map"));
	auto* resolution_edit = Util::SpinBox::create(2, 0.05, 100.0, tr("m", "meters"), 0.1);
	resolution_edit->setValue(0.5);
	connect(extent_box, QOverload<int>::of(&QComboBox::currentIndexChanged), resolution_edit, [resolution_edit](int index) {
		resolution_edit->setEnabled(index != 2);
	});
	auto* hint = new QLabel(tr("Please respect the terms of use of the service. The provider learns about the requested section of the map."));
	hint->setWordWrap(true);
	auto* button_box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(button_box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(button_box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	
	auto* layout = new QFormLayout(&dialog);
	layout->addRow(tr("Service:"), preset_box);
	layout->addRow(tr("Address:"), url_edit);
	layout->addRow(tr("Layers:"), layers_edit);
	layout->addRow(tr("Maximum zoom level:"), zoom_edit);
	layout->addRow(tr("Section:"), extent_box);
	layout->addRow(tr("Pixel size:"), resolution_edit);
	layout->addRow(hint);
	layout->addRow(button_box);
	
	auto const settings_key = [](int index, const char* name) {
		return QString(QString::number(index) + QLatin1Char('/') + QLatin1String(name));
	};
	auto const preset_changed = [&](int index) {
		auto const& preset = presets[index];
		auto const is_custom = !*preset.url;
		url_edit->setText(is_custom ? settings.value(settings_key(index, "url")).toString() : QString::fromLatin1(preset.url));
		url_edit->setEnabled(is_custom);
		layers_edit->setText(is_custom ? settings.value(settings_key(index, "layers")).toString() : QString::fromLatin1(preset.layers));
		layers_edit->setEnabled(is_custom && preset.service == Service::Wms);
		zoom_edit->setValue(is_custom ? settings.value(settings_key(index, "max_zoom"), preset.max_zoom).toInt() : preset.max_zoom);
		zoom_edit->setEnabled(is_custom && preset.service == Service::Tiles);
	};
	connect(preset_box, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, preset_changed);
	preset_box->setCurrentIndex(qBound(0, settings.value(QStringLiteral("service"), 0).toInt(), preset_box->count() - 1));
	preset_changed(preset_box->currentIndex());
	
	if (dialog.exec() != QDialog::Accepted)
		return;
	
	auto const index = preset_box->currentIndex();
	auto const url = url_edit->text().trimmed();
	settings.setValue(QStringLiteral("service"), index);
	if (!*presets[index].url)
	{
		settings.setValue(settings_key(index, "url"), url);
		settings.setValue(settings_key(index, "layers"), layers_edit->text());
		settings.setValue(settings_key(index, "max_zoom"), zoom_edit->value());
	}
	if (url.isEmpty())
		return;
	
	QString source;
	switch (presets[index].service)
	{
	case Service::Tiles:
		source = RasterTools::tileSource(url, zoom_edit->value());
		break;
	case Service::Wms:
		source = RasterTools::wmsSource(url, layers_edit->text().trimmed(), QStringLiteral("image/png"));
		break;
	case Service::Other:
		source = url;
		break;
	}
	
	if (extent_box->currentIndex() == 2)
	{
		auto const extension = QString(QLatin1Char('.') + QLatin1String(OnlineTemplate::fileExtension()));
		auto const path = outputPath(QStringLiteral("online"), extension, tr("Save the settings of the online map"),
		                             tr("Online map") + QLatin1String(" (*") + extension + QLatin1Char(')'));
		if (path.isEmpty())
			return;
		if (OnlineTemplate::saveSource(path, source))
			addTemplate(path);
		else
			QMessageBox::warning(window, tr("Error"), tr("Cannot save file\n%1").arg(path));
		return;
	}
	
	auto* widget = controller.getMainWidget();
	auto const map_extent = extent_box->currentIndex() == 0
	                        ? widget->getMapView()->calculateViewedRect(widget->viewportToView(widget->rect()))
	                        : map->calculateExtent();
	auto const& georef = map->getGeoreferencing();
	auto const extent = projectedExtent(georef, map_extent);
	
	auto const path = outputPath(QStringLiteral("online"));
	if (path.isEmpty())
		return;
	if (run(tr("Loading the online map..."), [&](const RasterTools::ProgressFunction& progress, QString* error) {
		return RasterTools::saveRasterSection(source, path, extent, georef.getProjectedCRSSpec(), resolution_edit->value(), progress, error);
	}))
	{
		addTemplate(path);
	}
}


// static
int RasterFeature::addContours(MapEditorController& controller, const QString& dem_path, const RasterTools::ContourOptions& options, const RasterTools::ProgressFunction& progress, QString* error)
{
	auto* map = controller.getMap();
	auto contours = RasterTools::createContours(dem_path, map->getGeoreferencing(), options, progress, error);
	if (contours.empty())
		return 0;
	
	auto* part = map->getCurrentPart();
	auto* undo_step = new DeleteObjectsUndoStep(map);
	map->clearObjectSelection(false);
	auto index = part->getNumObjects();
	for (auto& contour : contours)
	{
		auto* object = contour.release();
		map->addObject(object);
		undo_step->addObject(index++);
		map->addObjectToSelection(object, false);
	}
	map->setObjectsDirty();
	map->push(undo_step);
	map->emitSelectionChanged();
	return int(contours.size());
}


void RasterFeature::openTerrainModel()
{
	if (!ensureGeoreferenced())
		return;
	
	auto* window = controller.getWindow();
	QSettings settings;
	auto const directory_key = QStringLiteral("terrainModelDirectory");
	auto const dem_path = FileDialog::getOpenFileName(
	                          window, tr("Open terrain model"), settings.value(directory_key, QDir::homePath()).toString(),
	                          tr("Terrain models") + QLatin1String(" (*.tif *.tiff *.asc *.xyz *.dem *.hgt *.vrt *.img);;") + tr("All files (*.*)"));
	if (dem_path.isEmpty())
		return;
	settings.setValue(directory_key, QFileInfo(dem_path).absolutePath());
	showTerrainDialog(dem_path);
}


void RasterFeature::showPointCloudDialog()
{
	if (!ensureGeoreferenced())
		return;
	
	auto* window = controller.getWindow();
	QSettings settings;
	auto const directory_key = QStringLiteral("pointCloudDirectory");
	auto const patterns = PointCloud::supportsCompression() ? QLatin1String(" (*.las *.laz *.zip);;") : QLatin1String(" (*.las *.zip);;");
	auto const selected = QFileDialog::getOpenFileNames(
	                          window, tr("Open point clouds"), settings.value(directory_key, QDir::homePath()).toString(),
	                          tr("Point clouds") + patterns + tr("All files (*.*)"));
	if (selected.isEmpty())
		return;
	settings.setValue(directory_key, QFileInfo(selected.front()).absolutePath());
	auto const paths = PointCloud::expandArchives(selected);
	
	QDialog dialog(window, Qt::WindowSystemMenuHint | Qt::WindowTitleHint);
	dialog.setWindowTitle(tr("LiDAR point cloud"));
	auto options = PointCloud::Options{};
	auto* feature_check = new QCheckBox(tr("Create image of cliffs, dense vegetation, open land, and buildings"));
	feature_check->setChecked(true);
	auto* angle_edit = Util::SpinBox::create(0, 20.0, 89.0, QString(QChar(0x00b0)), 5.0);
	angle_edit->setValue(options.cliff_angle);
	auto* cliff_height_edit = Util::SpinBox::create(1, 0.1, 100.0, tr("m", "meters"), 0.5);
	cliff_height_edit->setValue(options.cliff_height);
	auto* height_check = new QCheckBox(tr("Create image of vegetation height"));
	auto* terrain_check = new QCheckBox(tr("Create terrain model, for contour lines and hillshade"));
	terrain_check->setChecked(true);
	auto* cell_size_edit = Util::SpinBox::create(2, 0.25, 20.0, tr("m", "meters"), 0.25);
	cell_size_edit->setValue(options.cell_size);
	auto* button_box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(button_box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(button_box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	connect(feature_check, &QCheckBox::toggled, angle_edit, &QWidget::setEnabled);
	connect(feature_check, &QCheckBox::toggled, cliff_height_edit, &QWidget::setEnabled);
	
	auto* layout = new QFormLayout(&dialog);
	layout->addRow(tr("Pixel size:"), cell_size_edit);
	layout->addRow(feature_check);
	layout->addRow(tr("Minimum slope of cliffs:"), angle_edit);
	layout->addRow(tr("Minimum height of cliffs:"), cliff_height_edit);
	layout->addRow(height_check);
	layout->addRow(terrain_check);
	layout->addRow(button_box);
	if (dialog.exec() != QDialog::Accepted)
		return;
	
	options.cell_size = cell_size_edit->value();
	options.cliff_angle = angle_edit->value();
	options.cliff_height = cliff_height_edit->value();
	options.default_crs = controller.getMap()->getGeoreferencing().getProjectedCRSSpec();
	PointCloud::Output output;
	if (feature_check->isChecked())
		output.feature_path = outputPath(QStringLiteral("features"));
	if (height_check->isChecked())
		output.height_path = outputPath(QStringLiteral("vegetation"));
	if (terrain_check->isChecked())
		output.terrain_path = outputPath(QStringLiteral("terrain"));
	if (output.feature_path.isEmpty() && output.height_path.isEmpty() && output.terrain_path.isEmpty())
		return;
	
	if (!run(tr("Processing the point cloud..."), [&](const RasterTools::ProgressFunction& progress, QString* error) {
		return PointCloud::process(paths, options, output, progress, error);
	}))
		return;
	for (auto const& path : { output.height_path, output.feature_path })
	{
		if (!path.isEmpty())
			addTemplate(path);
	}
	if (!output.terrain_path.isEmpty())
		showTerrainDialog(output.terrain_path);
}


void RasterFeature::showTerrainDialog(const QString& dem_path)
{
	auto* window = controller.getWindow();
	auto* map = controller.getMap();
	
	
	QDialog dialog(window, Qt::WindowSystemMenuHint | Qt::WindowTitleHint);
	dialog.setWindowTitle(tr("Terrain model"));
	
	auto* contours_check = new QCheckBox(tr("Create contour lines"));
	contours_check->setChecked(true);
	auto* symbol_box = new QComboBox();
	auto* index_box = new QComboBox();
	index_box->addItem(tr("- none -"));
	for (int i = 0; i < map->getNumSymbols(); ++i)
	{
		auto const* symbol = map->getSymbol(i);
		if (symbol->getType() != Symbol::Line && symbol->getType() != Symbol::Combined)
			continue;
		if (symbol->getContainedTypes() & Symbol::Area)
			continue;
		symbol_box->addItem(symbol->getNumberAndPlainTextName(), i);
		index_box->addItem(symbol->getNumberAndPlainTextName(), i);
		// The numbers of contour and index contour in all IOF symbol sets
		if (symbol->getNumberAsString() == QLatin1String("101"))
			symbol_box->setCurrentIndex(symbol_box->count() - 1);
		else if (symbol->getNumberAsString() == QLatin1String("102"))
			index_box->setCurrentIndex(index_box->count() - 1);
	}
	auto const defaults = RasterTools::ContourOptions{};
	auto* interval_edit = Util::SpinBox::create(2, 0.1, 1000.0, tr("m", "meters"), 0.5);
	interval_edit->setValue(defaults.interval);
	auto* smoothing_edit = new QSpinBox();
	smoothing_edit->setRange(0, 50);
	smoothing_edit->setValue(defaults.smoothing);
	auto* length_edit = Util::SpinBox::create(1, 0.0, 100.0, tr("mm", "millimeters"), 0.5);
	length_edit->setValue(defaults.min_length);
	auto* hillshade_check = new QCheckBox(tr("Create hillshade image"));
	auto* slope_check = new QCheckBox(tr("Create slope image"));
	auto* height_check = new QCheckBox(tr("Create image of vegetation height (needs a surface model)"));
	auto* button_box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	connect(button_box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(button_box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	for (auto* widget : std::initializer_list<QWidget*>{ symbol_box, index_box, interval_edit, smoothing_edit, length_edit })
		connect(contours_check, &QCheckBox::toggled, widget, &QWidget::setEnabled);
	
	auto* layout = new QFormLayout(&dialog);
	layout->addRow(contours_check);
	layout->addRow(tr("Contour symbol:"), symbol_box);
	layout->addRow(tr("Index contour symbol:"), index_box);
	layout->addRow(tr("Contour interval:"), interval_edit);
	layout->addRow(tr("Smoothing:"), smoothing_edit);
	layout->addRow(tr("Minimum length on the map:"), length_edit);
	layout->addRow(hillshade_check);
	layout->addRow(slope_check);
	layout->addRow(height_check);
	layout->addRow(button_box);
	
	if (dialog.exec() != QDialog::Accepted)
		return;
	
	if (contours_check->isChecked() && symbol_box->currentIndex() >= 0)
	{
		auto options = defaults;
		options.interval = interval_edit->value();
		options.smoothing = smoothing_edit->value();
		options.min_length = length_edit->value();
		options.symbol = map->getSymbol(symbol_box->currentData().toInt());
		if (index_box->currentIndex() > 0)
			options.index_symbol = map->getSymbol(index_box->currentData().toInt());
		auto count = 0;
		if (run(tr("Creating contour lines..."), [&](const RasterTools::ProgressFunction& progress, QString* error) {
			count = addContours(controller, dem_path, options, progress, error);
			return count > 0;
		}))
		{
			window->showStatusBarMessage(tr("%n contour line(s) created.", nullptr, count), 5000);
		}
	}
	
	if (hillshade_check->isChecked())
	{
		auto const path = outputPath(QStringLiteral("hillshade"));
		if (!path.isEmpty() && run(tr("Creating the hillshade image..."), [&](const RasterTools::ProgressFunction& progress, QString* error) {
			return RasterTools::createHillshade(dem_path, path, progress, error);
		}))
			addTemplate(path);
	}
	
	if (slope_check->isChecked())
	{
		auto const path = outputPath(QStringLiteral("slope"));
		if (!path.isEmpty() && run(tr("Creating the slope image..."), [&](const RasterTools::ProgressFunction& progress, QString* error) {
			return RasterTools::createSlopeImage(dem_path, path, 50, progress, error);
		}))
			addTemplate(path);
	}
	
	if (height_check->isChecked())
	{
		auto const surface_path = FileDialog::getOpenFileName(
		                              window, tr("Open surface model"), QFileInfo(dem_path).absolutePath(),
		                              tr("Surface models") + QLatin1String(" (*.tif *.tiff *.asc *.xyz *.dem *.hgt *.vrt *.img);;") + tr("All files (*.*)"));
		auto const path = surface_path.isEmpty() ? QString{} : outputPath(QStringLiteral("vegetation"));
		if (!path.isEmpty() && run(tr("Creating the vegetation height image..."), [&](const RasterTools::ProgressFunction& progress, QString* error) {
			return RasterTools::createHeightImage(surface_path, dem_path, path, 25, progress, error);
		}))
			addTemplate(path);
	}
}


}  // namespace OpenOrienteering
