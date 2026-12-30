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

#include "online_template.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include <cpl_conv.h>
#include <cpl_error.h>
#include <cpl_string.h>
#include <gdal.h>
#include <gdal_utils.h>

#include <Qt>
#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QIODevice>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPointF>
#include <QPolygonF>
#include <QStandardPaths>

#include "core/georeferencing.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "gdal/gdal_manager.h"
#include "util/util.h"


namespace OpenOrienteering {

namespace {

constexpr auto num_threads = 4;
constexpr auto max_cached_tiles = 600;       // about 150 MB
constexpr auto max_requests = 400;           // tiles for a single image
constexpr auto retry_interval = 30000;       // ms
constexpr auto max_output_resolution = 12.0; // pixels per mm, i.e. 300 dpi
constexpr auto min_level = -5;               // about 3 cm per pixel
constexpr auto max_level = 14;               // about 16 km per pixel


struct DatasetDeleter
{
	void operator()(void* dataset) const { GDALClose(dataset); }
};
using Dataset = std::unique_ptr<void, DatasetDeleter>;


/// The number of threads which may be using GDAL
std::mutex running_mutex;
std::condition_variable running_condition;
int running_threads = 0;

/// Gives pending network requests a chance to finish before GDAL is unloaded.
void waitForThreads()
{
	std::unique_lock<std::mutex> lock(running_mutex);
	running_condition.wait_for(lock, std::chrono::seconds(12), []() { return running_threads == 0; });
}


/// Loads and transforms a section of the online map.
QImage loadTile(GDALDatasetH dataset, const QRectF& rect, const QByteArray& crs)
{
	constexpr auto size = OnlineTemplate::tile_size;
	char** args = nullptr;
	auto const add_number = [&args](double value) { args = CSLAddString(args, QByteArray::number(value, 'f', 6)); };
	for (auto const* arg : { "-of", "MEM", "-r", "bilinear", "-dstalpha", "-ovr", "AUTO", "-t_srs" })
		args = CSLAddString(args, arg);
	args = CSLAddString(args, crs);
	args = CSLAddString(args, "-te");
	add_number(rect.left());
	add_number(rect.top());
	add_number(rect.right());
	add_number(rect.bottom());
	args = CSLAddString(args, "-ts");
	args = CSLAddString(args, QByteArray::number(size));
	args = CSLAddString(args, QByteArray::number(size));
	auto* options = GDALWarpAppOptionsNew(args, nullptr);
	CSLDestroy(args);
	
	CPLErrorReset();
	auto usage_error = 0;
	Dataset output { GDALWarp("", nullptr, 1, &dataset, options, &usage_error) };
	GDALWarpAppOptionsFree(options);
	if (!output || usage_error || CPLGetLastErrorType() == CE_Failure)
		return {};
	
	// Gray, gray+alpha, RGB+alpha, or RGBA (+alpha)
	auto const num_bands = GDALGetRasterCount(output.get());
	auto const is_gray = num_bands < 4;
	int bands[4] = { is_gray ? 1 : 3, is_gray ? 1 : 2, 1, num_bands };  // BGRA
	QImage image(size, size, QImage::Format_ARGB32);
	if (num_bands < 2 || image.isNull())
		return {};
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
	std::reverse(bands, bands + 4);
#endif
	if (GDALDatasetRasterIO(output.get(), GF_Read, 0, 0, size, size, image.bits(), size, size, GDT_Byte,
	                        4, bands, 4, image.bytesPerLine(), 1) != CE_None)
		return {};
	return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

}  // namespace



/**
 * The data which is shared with the threads.
 * 
 * The threads don't access the template. They may continue after the template
 * is deleted, until the current network request is finished.
 */
struct OnlineTemplate::Loader
{
	std::mutex mutex;
	std::condition_variable work_available;
	std::condition_variable work_done;
	std::deque<TileKey> requests;
	std::vector<TileKey> active;
	std::vector<std::pair<TileKey, QImage>> finished;
	QByteArray source;
	QByteArray crs;
	int generation = 0;              ///< Incremented when the CRS changes
	bool stopped = false;
	OnlineTemplate* receiver = nullptr;
	
	void run()
	{
		Dataset dataset;
		std::unique_lock<std::mutex> lock(mutex);
		while (true)
		{
			work_available.wait(lock, [this]() { return stopped || !requests.empty(); });
			if (stopped)
				break;
			auto const key = requests.front();
			requests.pop_front();
			active.push_back(key);
			auto const current_crs = crs;
			auto const current_generation = generation;
			lock.unlock();
			
			// GDAL datasets must not be shared by threads.
			if (!dataset)
				dataset.reset(GDALOpenEx(source, GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
			QImage image;
			if (dataset)
				image = loadTile(dataset.get(), tileRect(key), current_crs);
			
			lock.lock();
			active.erase(std::find(active.begin(), active.end(), key));
			if (current_generation == generation && !stopped)
			{
				finished.emplace_back(key, image);
				if (finished.size() == 1 && receiver)
					QMetaObject::invokeMethod(receiver, [receiver = receiver]() { receiver->takeFinishedTiles(); }, Qt::QueuedConnection);
			}
			work_done.notify_all();
		}
	}
	
	static void start(const std::shared_ptr<Loader>& loader)
	{
		static bool registered = false;
		if (!registered)
		{
			qAddPostRoutine(waitForThreads);
			registered = true;
		}
		for (int i = 0; i < num_threads; ++i)
		{
			{
				std::lock_guard<std::mutex> lock(running_mutex);
				++running_threads;
			}
			std::thread([loader]() {
				loader->run();
				std::lock_guard<std::mutex> lock(running_mutex);
				--running_threads;
				running_condition.notify_all();
			}).detach();
		}
	}
	
	void stop()
	{
		std::lock_guard<std::mutex> lock(mutex);
		stopped = true;
		receiver = nullptr;
		requests.clear();
		work_available.notify_all();
		work_done.notify_all();
	}
};



// static
bool OnlineTemplate::saveSource(const QString& path, const QString& source)
{
	QFile file(path);
	auto adjusted = source;
	// Quick feedback is more important than completeness. Repeated requests are
	// avoided by the cache, in accordance with the usual terms of use.
	adjusted.replace(QLatin1String("<Timeout>30</Timeout>"), QLatin1String("<Timeout>10</Timeout><Cache/>"));
	auto const data = adjusted.toUtf8();
	return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.flush();
}


OnlineTemplate::OnlineTemplate(const QString& path, Map* map)
: Template(path, map)
{
	is_georeferenced = true;
}

OnlineTemplate::OnlineTemplate(const OnlineTemplate& proto)
: Template(proto)
, source(proto.source)
{
	if (getTemplateState() == Loaded)
		loadTemplateFileImpl();
}

OnlineTemplate::~OnlineTemplate()
{
	if (template_state == Loaded)
		unloadTemplateFile();
	unloadTemplateFileImpl();
}

OnlineTemplate* OnlineTemplate::duplicate() const
{
	return new OnlineTemplate(*this);
}


const char* OnlineTemplate::getTemplateType() const
{
	return "OnlineTemplate";
}

bool OnlineTemplate::isRasterGraphics() const
{
	return true;
}

bool OnlineTemplate::canChangeTemplateGeoreferenced() const
{
	return false;
}

bool OnlineTemplate::hasAlpha() const
{
	return true;
}


bool OnlineTemplate::preLoadSetup(QWidget* /*dialog_parent*/)
{
	is_georeferenced = true;
	return true;
}

bool OnlineTemplate::postLoadSetup(QWidget* /*dialog_parent*/, bool& out_center_in_view)
{
	out_center_in_view = false;
	return true;
}


bool OnlineTemplate::loadTemplateFileImpl()
{
	if (map->getGeoreferencing().getState() != Georeferencing::Geospatial)
	{
		setErrorString(tr("The map must be georeferenced."));
		return false;
	}
	
	constexpr auto max_size = 100000;
	QFile file(template_path);
	if (!file.open(QIODevice::ReadOnly) || file.size() > max_size)
		return false;
	source = QString::fromUtf8(file.readAll()).trimmed();
	if (source.isEmpty())
		return false;
	
	GdalManager();  // Registers the drivers.
	if (!CPLGetConfigOption("GDAL_DEFAULT_WMS_CACHE_PATH", nullptr))
	{
		auto const cache_path = QString(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QLatin1String("/online-maps"));
		CPLSetConfigOption("GDAL_DEFAULT_WMS_CACHE_PATH", cache_path.toUtf8());
	}
	is_georeferenced = true;
	crs_spec = map->getGeoreferencing().getProjectedCRSSpec();
	loader = std::make_shared<Loader>();
	loader->source = source.toUtf8();
	loader->crs = crs_spec.toUtf8();
	loader->receiver = this;
	Loader::start(loader);
	return true;
}


void OnlineTemplate::unloadTemplateFileImpl()
{
	if (loader)
		loader->stop();
	loader.reset();
	tiles.clear();
}


// static
QRectF OnlineTemplate::tileRect(const TileKey& key)
{
	auto const size = std::ldexp(double(tile_size), key.level);
	return { key.x * size, key.y * size, size, size };
}


// static
std::vector<OnlineTemplate::TileKey> OnlineTemplate::tilesFor(const QRectF& projected_extent, int level)
{
	auto const size = std::ldexp(double(tile_size), level);
	auto const first_x = int(std::floor(projected_extent.left() / size));
	auto const last_x  = int(std::floor(projected_extent.right() / size));
	auto const first_y = int(std::floor(projected_extent.top() / size));
	auto const last_y  = int(std::floor(projected_extent.bottom() / size));
	std::vector<TileKey> result;
	for (auto y = first_y; y <= last_y; ++y)
	{
		for (auto x = first_x; x <= last_x; ++x)
			result.push_back({level, x, y});
	}
	auto const distance = [&](const TileKey& key) {
		return std::hypot(key.x - 0.5 * (first_x + last_x), key.y - 0.5 * (first_y + last_y));
	};
	std::stable_sort(begin(result), end(result), [&](const TileKey& a, const TileKey& b) { return distance(a) < distance(b); });
	return result;
}


void OnlineTemplate::checkCrs() const
{
	auto const current_spec = map->getGeoreferencing().getProjectedCRSSpec();
	if (current_spec == crs_spec)
		return;
	crs_spec = current_spec;
	tiles.clear();
	std::lock_guard<std::mutex> lock(loader->mutex);
	loader->crs = crs_spec.toUtf8();
	loader->requests.clear();
	loader->finished.clear();
	++loader->generation;
}


void OnlineTemplate::takeFinishedTiles()
{
	if (!loader)
		return;
	std::vector<std::pair<TileKey, QImage>> finished;
	{
		std::lock_guard<std::mutex> lock(loader->mutex);
		finished.swap(loader->finished);
	}
	if (finished.empty())
		return;
	for (auto& item : finished)
	{
		auto& tile = tiles[item.first];
		tile.last_use = ++sequence_number;
		tile.failed_at = item.second.isNull() ? QDateTime::currentMSecsSinceEpoch() : 0;
		tile.image = std::move(item.second);
	}
	setTemplateAreaDirty();
}


void OnlineTemplate::drawTile(QPainter* painter, const TileKey& key, const QTransform& projected_to_map) const
{
	auto& tile = tiles[key];
	tile.last_use = ++sequence_number;
	auto const rect = tileRect(key);
	// From pixels (y axis down) to projected coordinates (y axis up)
	auto const pixel_size = rect.width() / tile_size;
	auto const pixel_to_projected = QTransform(pixel_size, 0, 0, -pixel_size, rect.left(), rect.bottom());
	painter->save();
	painter->setTransform(pixel_to_projected * projected_to_map, true);
	painter->drawImage(QPointF(0, 0), tile.image);
	painter->restore();
}


void OnlineTemplate::drawTemplate(QPainter* painter, const QRectF& clip_rect, double /*scale*/, bool on_screen, qreal opacity) const
{
	auto const& georef = map->getGeoreferencing();
	if (!loader || clip_rect.isEmpty() || georef.getState() != Georeferencing::Geospatial)
		return;
	checkCrs();
	if (!on_screen)
		const_cast<OnlineTemplate*>(this)->takeFinishedTiles();
	
	// Determine the transformation, and the resolution
	auto const origin = clip_rect.center();
	auto const p0 = georef.toProjectedCoords(MapCoordF(origin));
	auto const px = georef.toProjectedCoords(MapCoordF(origin.x() + 1, origin.y())) - p0;
	auto const py = georef.toProjectedCoords(MapCoordF(origin.x(), origin.y() + 1)) - p0;
	auto const map_to_projected = QTransform(px.x(), px.y(), py.x(), py.y(),
	                                         p0.x() - origin.x() * px.x() - origin.y() * py.x(),
	                                         p0.y() - origin.x() * px.y() - origin.y() * py.y());
	auto invertible = false;
	auto const projected_to_map = map_to_projected.inverted(&invertible);
	auto pixels_per_mm = std::sqrt(std::abs(painter->combinedTransform().determinant()));
	if (!on_screen)
		pixels_per_mm = std::min(pixels_per_mm, max_output_resolution);
	if (!invertible || !(pixels_per_mm > 0))
		return;
	
	auto const extent = map_to_projected.map(QPolygonF(clip_rect)).boundingRect();
	auto const resolution = std::hypot(px.x(), px.y()) / pixels_per_mm;
	auto level = qBound(min_level, int(std::lround(std::log2(resolution))), max_level);
	auto const num_tiles = [&extent](int level) {
		auto const size = std::ldexp(double(tile_size), level);
		return (extent.width() / size + 1) * (extent.height() / size + 1);
	};
	while (level < max_level && num_tiles(level) > max_requests)
		++level;
	if (num_tiles(level) > max_requests)
		return;
	
	auto const keys = tilesFor(extent, level);
	auto const now = QDateTime::currentMSecsSinceEpoch();
	std::vector<TileKey> missing;
	for (auto const& key : keys)
	{
		auto const tile = tiles.constFind(key);
		if (tile == tiles.constEnd() || (tile->image.isNull() && (!on_screen || now - tile->failed_at > retry_interval)))
			missing.push_back(key);
	}
	{
		std::lock_guard<std::mutex> lock(loader->mutex);
		auto& requests = loader->requests;
		// The clip rectangle may be only a part of the visible area. So other
		// requests are kept, but the new ones come first.
		auto const is_obsolete = [&](const TileKey& key) {
			return key.level != level || std::find(missing.begin(), missing.end(), key) != missing.end();
		};
		requests.erase(std::remove_if(requests.begin(), requests.end(), is_obsolete), requests.end());
		for (auto it = missing.rbegin(); it != missing.rend(); ++it)
		{
			auto const& key = *it;
			auto const is_active = std::find(loader->active.begin(), loader->active.end(), key) != loader->active.end();
			auto const is_finished = std::any_of(loader->finished.begin(), loader->finished.end(), [&key](auto const& item) { return item.first == key; });
			if (!is_active && !is_finished)
				requests.push_front(key);
		}
		if (requests.size() > max_requests)
			requests.resize(max_requests, TileKey{});
		loader->work_available.notify_all();
	}
	if (!on_screen && !missing.empty())
	{
		{
			std::unique_lock<std::mutex> lock(loader->mutex);
			loader->work_done.wait_for(lock, std::chrono::seconds(60), [this]() { return loader->stopped || (loader->requests.empty() && loader->active.empty()); });
		}
		const_cast<OnlineTemplate*>(this)->takeFinishedTiles();
	}
	
	painter->setOpacity(opacity);
	painter->setRenderHint(QPainter::SmoothPixmapTransform);
	painter->setRenderHint(QPainter::Antialiasing, false);  // no gaps between tiles
	auto const is_available = [this](const TileKey& key) {
		auto const tile = tiles.constFind(key);
		return tile != tiles.constEnd() && !tile->image.isNull();
	};
	
	// While loading, enlarged tiles from lower levels of detail are displayed.
	// Overlapping tiles must be avoided because of the opacity.
	std::vector<TileKey> available;
	for (auto const& key : keys)
	{
		if (is_available(key))
		{
			available.push_back(key);
			continue;
		}
		auto parent = key;
		for (int i = 0; i < 6; ++i)
		{
			parent = { parent.level + 1, int(std::floor(parent.x / 2.0)), int(std::floor(parent.y / 2.0)) };
			if (is_available(parent))
			{
				painter->save();
				painter->setClipRect(clip_rect, Qt::IntersectClip);
				QPainterPath path;
				path.addPolygon(projected_to_map.map(QPolygonF(tileRect(key))));
				painter->setClipPath(path, Qt::IntersectClip);
				drawTile(painter, parent, projected_to_map);
				painter->restore();
				break;
			}
		}
	}
	for (auto const& key : available)
		drawTile(painter, key, projected_to_map);
	
	limitCache();
}


void OnlineTemplate::limitCache() const
{
	if (tiles.size() <= max_cached_tiles)
		return;
	std::vector<qint64> ages;
	ages.reserve(std::size_t(tiles.size()));
	for (auto const& tile : qAsConst(tiles))
		ages.push_back(tile.last_use);
	auto const middle = ages.begin() + int(ages.size() - max_cached_tiles * 3 / 4);
	std::nth_element(ages.begin(), middle, ages.end());
	auto const limit = *middle;
	for (auto it = tiles.begin(); it != tiles.end(); )
	{
		if (it->last_use < limit)
			it = tiles.erase(it);
		else
			++it;
	}
}


QRectF OnlineTemplate::calculateTemplateBoundingBox() const
{
	return map->calculateExtent();
}

QRectF OnlineTemplate::getTemplateExtent() const
{
	return calculateTemplateBoundingBox();
}

void OnlineTemplate::setTemplateAreaDirty()
{
	// Everything which is visible. The map widget clips the area.
	constexpr auto size = 1.0e6;
	map->setTemplateAreaDirty(this, QRectF(-size, -size, 2 * size, 2 * size), 0);
}


bool OnlineTemplate::isLoading() const
{
	if (!loader)
		return false;
	std::lock_guard<std::mutex> lock(loader->mutex);
	return !loader->requests.empty() || !loader->active.empty() || !loader->finished.empty();
}


}  // namespace OpenOrienteering
