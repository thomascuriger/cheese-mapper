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

#include "route_finder.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>

#include <Qt>
#include <QtGlobal>
#include <QColor>
#include <QImage>
#include <QLatin1String>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QString>

#include "core/map.h"
#include "core/map_part.h"
#include "core/path_coord.h"
#include "core/objects/object.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/symbol.h"


namespace OpenOrienteering {

namespace {

constexpr auto infinity = std::numeric_limits<double>::infinity();

QPainterPath makePainterPath(const PathObject& object)
{
	QPainterPath path;
	path.setFillRule(Qt::OddEvenFill);
	for (auto const& part : object.parts())
	{
		auto is_first = true;
		for (auto const& coord : part.path_coords)
		{
			if (is_first)
				path.moveTo(coord.pos);
			else
				path.lineTo(coord.pos);
			is_first = false;
		}
		if (part.isClosed())
			path.closeSubpath();
	}
	return path;
}

/// Translates symbol numbers from ISOM 2000 and ISSOM 2007 to ISOM 2017-2.
int currentNumber(int number)
{
	switch (number)
	{
	case 203:  // passable rock face
		return 202;
	case 204:  // boulder etc.
	case 205:
	case 206:
	case 207:
	case 209:
		return 0;
	case 211:  // open sandy ground
		return 213;
	case 212:  // bare rock
		return 214;
	case 304:  // uncrossable river
		return 301;
	case 305:  // crossable watercourse
		return 304;
	case 306:  // small watercourse
		return 305;
	case 307:  // minor water channel, narrow marsh
	case 308:
		return 306;
	case 309:  // uncrossable marsh
		return 307;
	case 310:  // marsh
		return 308;
	case 311:  // indistinct marsh
		return 310;
	case 411:  // forest runnable in one direction
		return 406;
	case 415:  // cultivated land
		return 412;
	case 412:  // orchard
		return 413;
	case 413:  // vineyard
		return 414;
	case 414:  // boundaries
	case 416:
		return 0;
	case 421:  // impassable vegetation (ISSOM)
		return 411;
	case 501:  // motorway, major road, minor road
		return 502;
	case 504:  // road
		return 503;
	case 505:  // vehicle track
		return 504;
	case 506:  // footpath
		return 505;
	case 507:  // small path
		return 506;
	case 508:  // less distinct small path
		return 507;
	case 509:  // narrow ride
		return 508;
	case 513:  // crossing points
	case 514:
	case 525:
		return 519;
	case 515:  // railway
		return 509;
	case 516:  // power lines
	case 517:
		return 0;
	case 518:  // tunnel
		return 512;
	case 519:  // stone wall
		return 513;
	case 520:  // ruined stone wall
		return 514;
	case 521:  // high stone wall
		return 515;
	case 522:  // fence
		return 516;
	case 523:  // ruined fence
		return 517;
	case 524:  // high fence
		return 518;
	case 526:  // building
		return 521;
	case 527:  // settlement, permanently out of bounds
	case 528:
		return 520;
	case 529:  // paved area
		return 501;
	case 532:  // grave
		return 0;
	case 533:  // crossable pipeline
		return 528;
	case 534:  // uncrossable pipeline
		return 529;
	case 707:  // uncrossable boundary
		return 708;
	case 708:  // crossing point
		return 710;
	default:
		return number;
	}
}

}  // namespace



// static
bool RouteFinder::isSprintMap(const Map& map)
{
	auto const id = map.symbolSetId();
	if (!id.isEmpty())
		return id.contains(QLatin1String("ISSprOM")) || id.contains(QLatin1String("ISSOM"));
	return map.getScaleDenominator() <= 5000;
}


// static
bool RouteFinder::usesOldNumbers(const Map& map)
{
	auto const id = map.symbolSetId();
	return id == QLatin1String("ISOM2000") || id.startsWith(QLatin1String("ISOM 2000")) || id.contains(QLatin1String("ISSOM"));
}


// static
bool RouteFinder::isSupported(const Map& map)
{
	auto const id = map.symbolSetId();
	return id.isEmpty() || id.contains(QLatin1String("ISOM")) || id.contains(QLatin1String("ISSOM")) || id.contains(QLatin1String("ISSprOM"));
}


// static
RouteFinder::Runnability RouteFinder::runnability(const Symbol& symbol, bool is_sprint, bool is_old)
{
	auto const numbers = symbol.getNumberAsString().split(QLatin1Char('.'));
	auto const number = is_old ? currentNumber(numbers.front().toInt()) : numbers.front().toInt();
	auto const minor = numbers.size() > 1 ? numbers[1].toInt() : -1;
	auto const is_area = symbol.getContainedTypes() & Symbol::Area;
	auto const is_point = symbol.getType() == Symbol::Point;
	Runnability const ignored = { Runnability::Ignored, 0 };
	if (symbol.isHidden() || symbol.isHelperSymbol() || symbol.getType() == Symbol::Text)
		return ignored;
	if (is_point)
	{
		if (number == 519 || number == 710)
			return { Runnability::Crossing, 0.8 };
		return ignored;
	}
	
	switch (number)
	{
	// Rocks
	case 201:
	case 206:
		return { Runnability::Barrier, 0 };
	case 202:
		return { Runnability::Obstacle, 0.1 };
	case 208:
	case 210:
	case 213:
		return { Runnability::Slow, 0.6 };
	case 209:
	case 211:
		return { Runnability::Slow, 0.4 };
	case 212:
		return { Runnability::Slow, 0.15 };
	case 215:
		return { Runnability::Obstacle, 0.3 };
	// Water
	case 301:
	case 307:
		return { Runnability::Water, 0 };
	case 302:
		if (is_area)
			return { Runnability::Slow, 0.25 };
		return ignored;  // border line
	case 304:
		return { Runnability::Obstacle, 0.2 };
	case 305:
	case 309:
		return { Runnability::Obstacle, 0.4 };
	case 308:
		return { Runnability::Slow, 0.5 };
	case 310:
		return { Runnability::Slow, 0.65 };
	// Vegetation
	case 401:
		return { Runnability::Ground, 0.95 };
	case 402:
		return { Runnability::Ground, 0.9 };
	case 403:
	case 404:
		return { Runnability::Ground, 0.75 };
	case 406:
	case 407:
		return { Runnability::Slow, 0.6 };
	case 408:
	case 409:
		return { Runnability::Slow, 0.35 };
	case 410:
		if (is_sprint)
			return { Runnability::Barrier, 0 };
		return { Runnability::Slow, 0.12 };
	case 411:
		return { Runnability::Barrier, 0 };
	case 412:
		return { Runnability::Ground, 0.7 };
	case 413:
		return { Runnability::Ground, 0.85 };
	case 414:
		return { Runnability::Ground, 0.6 };
	// Man-made features
	case 501:
		if (is_area)
			return { Runnability::Ground, 1 };
		if (is_sprint && minor >= 6)
			return { Runnability::Path, 1 };
		return ignored;  // border line
	case 502:
	case 503:
		return { Runnability::Path, 1 };
	case 504:
		return { Runnability::Path, 0.98 };
	case 505:
		return { Runnability::Path, 0.95 };
	case 506:
		return { Runnability::Path, 0.9 };
	case 507:
		return { Runnability::Path, 0.85 };
	case 508:
		return { Runnability::Path, 0.8 };
	case 509:
	case 523:
	case 528:
		return { Runnability::Obstacle, 0.3 };
	case 512:
		return { Runnability::Path, 0.95 };
	case 513:
	case 516:
		return { Runnability::Obstacle, 0.15 };
	case 514:
	case 517:
		return { Runnability::Obstacle, 0.4 };
	case 522:
		if (is_area)
			return { Runnability::Ground, 0.9 };
		return ignored;  // border line
	case 532:
		return { Runnability::Path, 0.6 };
	case 515:
	case 518:
	case 520:
	case 521:
	case 529:
	case 708:
	case 709:
	case 711:
	case 714:
		return { Runnability::Barrier, 0 };
	default:
		return ignored;
	}
}



RouteFinder::RouteFinder(const Map& map, const QRectF& extent, const RouteOptions& options)
: options(options)
, cell_size(options.cell_size)
, origin(extent.topLeft())
{
	if (extent.width() * extent.height() / (cell_size * cell_size) > max_cells)
		cell_size = std::sqrt(extent.width() * extent.height() / max_cells);
	cell_meters = 0.001 * cell_size * map.getScaleDenominator();
	width = std::max(3, int(std::ceil(extent.width() / cell_size)));
	height = std::max(3, int(std::ceil(extent.height() / cell_size)));
	
	QImage image(width, height, QImage::Format_RGB32);
	auto const gray = [](double speed) {
		auto const value = qBound(0, qRound(100 * speed), 100);
		return QColor(value, value, value);
	};
	image.fill(gray(default_speed));
	
	// Sort the objects by the order of drawing
	auto const is_sprint = isSprintMap(map);
	auto const is_old = usesOldNumbers(map);
	struct Item
	{
		const Object* object;
		Runnability runnability;
	};
	std::vector<Item> items;
	map.applyOnAllObjects([&](const Object* object) {
		auto const* symbol = object->getSymbol();
		if (!symbol)
			return;
		auto const runnability = RouteFinder::runnability(*symbol, is_sprint, is_old);
		if (runnability.kind == Runnability::Ignored)
			return;
		object->update();
		// The extent of the object is empty when the symbol isn't drawn.
		auto bounds = QRectF(-1, -1, 2, 2);
		if (object->getType() == Object::Path)
			bounds = makePainterPath(*object->asPath()).boundingRect().adjusted(-1, -1, 1, 1);
		else if (object->getType() == Object::Point)
			bounds.translate(static_cast<const PointObject*>(object)->getCoordF());
		else
			return;
		if (bounds.intersects(extent))
			items.push_back({object, runnability});
	});
	std::stable_sort(begin(items), end(items), [](const Item& a, const Item& b) {
		return a.runnability.kind < b.runnability.kind;
	});
	
	{
		QPainter painter(&image);
		painter.scale(1 / cell_size, 1 / cell_size);
		painter.translate(-origin);
		for (auto const& item : items)
		{
			auto const& symbol = *item.object->getSymbol();
			auto const color = gray(item.runnability.speed);
			auto const kind = item.runnability.kind;
			// Slow areas may overlap. The lowest speed is relevant.
			auto const reduces_speed = kind == Runnability::Slow || kind == Runnability::Obstacle;
			painter.setCompositionMode(reduces_speed ? QPainter::CompositionMode_Darken : QPainter::CompositionMode_SourceOver);
			if (item.object->getType() == Object::Point)
			{
				painter.setPen(Qt::NoPen);
				painter.setBrush(color);
				auto const radius = std::max(1.0, 2 * cell_size);
				painter.drawEllipse(QPointF(static_cast<const PointObject*>(item.object)->getCoordF()), radius, radius);
				continue;
			}
			if (item.object->getType() != Object::Path)
				continue;
			
			auto const path = makePainterPath(*item.object->asPath());
			if (symbol.getContainedTypes() & Symbol::Area)
			{
				painter.fillPath(path, color);
				continue;
			}
			// Lines must not have got diagonal gaps.
			auto line_width = 1.5 * cell_size;
			if (kind == Runnability::Path && symbol.getType() == Symbol::Line)
				line_width = std::max(line_width, 0.001 * symbol.asLine()->getLineWidth());
			painter.setBrush(Qt::NoBrush);
			painter.setPen(QPen(color, line_width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
			painter.drawPath(path);
		}
	}
	
	speeds.resize(std::size_t(width) * std::size_t(height));
	for (int y = 0; y < height; ++y)
	{
		auto const* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
		for (int x = 0; x < width; ++x)
			speeds[index(x, y)] = static_cast<unsigned char>(qRed(line[x]));
	}
}


QRectF RouteFinder::extent() const
{
	return { origin, QSizeF(width * cell_size, height * cell_size) };
}


void RouteFinder::setElevations(std::vector<float> values)
{
	Q_ASSERT(values.empty() || values.size() == speeds.size());
	elevations = std::move(values);
}


RouteFinder::Cell RouteFinder::cellAt(const MapCoordF& position) const
{
	return { int(std::floor((position.x() - origin.x()) / cell_size)), int(std::floor((position.y() - origin.y()) / cell_size)) };
}

MapCoordF RouteFinder::center(Cell cell) const
{
	return origin + MapCoordF((cell.x + 0.5) * cell_size, (cell.y + 0.5) * cell_size);
}

double RouteFinder::speedAt(const MapCoordF& position) const
{
	auto const cell = cellAt(position);
	return contains(cell.x, cell.y) ? 0.01 * speeds[index(cell.x, cell.y)] : 0.0;
}


/// Controls may be on a barrier, e.g. at a cliff or the corner of a building.
bool RouteFinder::findPassableCell(Cell& cell) const
{
	auto const max_distance = int(std::ceil(3 / cell_size));
	auto best = cell;
	auto best_distance = std::numeric_limits<int>::max();
	for (int dy = -max_distance; dy <= max_distance; ++dy)
	{
		for (int dx = -max_distance; dx <= max_distance; ++dx)
		{
			auto const distance = dx * dx + dy * dy;
			if (distance < best_distance && contains(cell.x + dx, cell.y + dy) && speeds[index(cell.x + dx, cell.y + dy)] > 0)
			{
				best = { cell.x + dx, cell.y + dy };
				best_distance = distance;
			}
		}
	}
	cell = best;
	return best_distance != std::numeric_limits<int>::max();
}


double RouteFinder::segmentTime(const MapCoordF& from, const MapCoordF& to, double* climb) const
{
	auto const distance = from.distanceTo(to) / cell_size;
	auto const steps = std::max(1, int(std::ceil(2 * distance)));
	auto const pace = 0.001 * options.pace;  // seconds per meter
	auto time = 0.0;
	auto last = cellAt(from);
	auto last_elevation = std::numeric_limits<float>::quiet_NaN();
	for (int i = 0; i <= steps; ++i)
	{
		auto const cell = cellAt(from + (to - from) * (double(i) / steps));
		if (!contains(cell.x, cell.y))
			return infinity;
		auto const speed = speeds[index(cell.x, cell.y)];
		if (speed == 0)
			return infinity;
		// Don't slip through the corner between two barriers.
		if (cell.x != last.x && cell.y != last.y
		    && speeds[index(cell.x, last.y)] == 0 && speeds[index(last.x, cell.y)] == 0)
			return infinity;
		last = cell;
		
		auto const weight = (i == 0 || i == steps) ? 0.5 : 1.0;
		time += weight * distance / steps * cell_meters * pace * 100 / speed;
		if (!elevations.empty())
		{
			auto const elevation = elevations[index(cell.x, cell.y)];
			auto const difference = double(elevation - last_elevation);
			if (difference > 0)
			{
				time += difference * options.climb_factor * pace;
				if (climb)
					*climb += difference;
			}
			if (!std::isnan(elevation))
				last_elevation = elevation;
		}
	}
	return time;
}


std::vector<RouteFinder::Cell> RouteFinder::search(Cell from, Cell to, const std::vector<float>& penalties, const std::function<bool ()>& is_canceled) const
{
	// A* search. Steps in 16 directions give a good approximation of straight lines.
	struct Step
	{
		int dx;
		int dy;
	};
	static constexpr Step steps[16] = {
	    { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 },
	    { 2, 1 }, { 1, 2 }, { -1, 2 }, { -2, 1 }, { -2, -1 }, { -1, -2 }, { 1, -2 }, { 2, -1 },
	};
	constexpr quint8 unknown = 255;
	auto const pace = 0.001 * options.pace * cell_meters;  // seconds per cell
	
	std::vector<float> times(speeds.size(), std::numeric_limits<float>::infinity());
	std::vector<quint8> directions(speeds.size(), unknown);
	struct Entry
	{
		float estimate;
		float time;
		int x;
		int y;
		bool operator<(const Entry& other) const { return estimate > other.estimate; }
	};
	std::priority_queue<Entry> queue;
	auto const estimate = [&](int x, int y) {
		return float(0.999 * pace * std::hypot(x - to.x, y - to.y));
	};
	times[index(from.x, from.y)] = 0;
	queue.push({ estimate(from.x, from.y), 0, from.x, from.y });
	
	auto counter = 0;
	auto found = false;
	while (!queue.empty())
	{
		auto const entry = queue.top();
		queue.pop();
		auto const current = index(entry.x, entry.y);
		if (entry.time > times[current])
			continue;  // outdated
		if (entry.x == to.x && entry.y == to.y)
		{
			found = true;
			break;
		}
		if (counter++ % 100000 == 0 && is_canceled && is_canceled())
			return {};
		
		for (int i = 0; i < 16; ++i)
		{
			auto const step = steps[i];
			auto const x = entry.x + step.dx;
			auto const y = entry.y + step.dy;
			if (!contains(x, y))
				continue;
			auto const next = index(x, y);
			if (speeds[next] == 0)
				continue;
			
			auto slowness = 50.0 / speeds[current] + 50.0 / speeds[next];
			auto penalty = penalties.empty() ? 1.0f : penalties[next];
			if (i >= 4)
			{
				// The two cells next to the line
				auto const x1 = entry.x + (i < 8 ? step.dx : step.dx / 2);
				auto const y1 = entry.y + (i < 8 ? 0 : step.dy / 2);
				auto const x2 = entry.x + (i < 8 ? 0 : step.dx - step.dx / 2);
				auto const y2 = entry.y + (i < 8 ? step.dy : step.dy - step.dy / 2);
				auto const speed1 = speeds[index(x1, y1)];
				auto const speed2 = speeds[index(x2, y2)];
				if (speed1 == 0 || speed2 == 0)
					continue;
				if (i >= 8)
					slowness = 0.5 * slowness + 25.0 / speed1 + 25.0 / speed2;
			}
			auto time = pace * slowness * std::sqrt(double(step.dx * step.dx + step.dy * step.dy)) * double(penalty);
			if (!elevations.empty())
			{
				auto const difference = double(elevations[next] - elevations[current]);
				if (difference > 0)
					time += 0.001 * options.pace * options.climb_factor * difference;
			}
			auto const new_time = entry.time + float(time);
			if (new_time < times[next])
			{
				times[next] = new_time;
				directions[next] = quint8(i);
				queue.push({ new_time + estimate(x, y), new_time, x, y });
			}
		}
	}
	if (!found)
		return {};
	
	std::vector<Cell> cells;
	auto cell = to;
	while (cell.x != from.x || cell.y != from.y)
	{
		cells.push_back(cell);
		auto const& step = steps[directions[index(cell.x, cell.y)]];
		cell.x -= step.dx;
		cell.y -= step.dy;
	}
	cells.push_back(from);
	std::reverse(begin(cells), end(cells));
	return cells;
}


Route RouteFinder::makeRoute(const std::vector<Cell>& cells, const MapCoordF& from, const MapCoordF& to) const
{
	// Replace zigzag lines by straight lines where this isn't slower.
	std::vector<MapCoordF> points = { center(cells.front()) };
	std::size_t first = 0;
	while (first + 1 < cells.size())
	{
		auto best = first + 1;
		auto cell_time = segmentTime(center(cells[first]), center(cells[best]));
		constexpr std::size_t max_steps = 400;
		for (auto last = first + 2; last < std::min(cells.size(), first + max_steps); ++last)
		{
			cell_time += segmentTime(center(cells[last - 1]), center(cells[last]));
			auto const time = segmentTime(center(cells[first]), center(cells[last]));
			if (time <= cell_time * 1.002)
				best = last;
			else if (last > best + 60)
				break;
		}
		points.push_back(center(cells[best]));
		first = best;
	}
	auto route = evaluate(points);
	// The exact position may be on a barrier.
	route.points.front() = from;
	route.points.back() = to;
	return route;
}


Route RouteFinder::evaluate(std::vector<MapCoordF> points) const
{
	Route route;
	for (std::size_t i = 1; i < points.size(); ++i)
	{
		route.length += points[i - 1].distanceTo(points[i]) / cell_size * cell_meters;
		route.time += segmentTime(points[i - 1], points[i], &route.climb);
	}
	route.points = std::move(points);
	return route;
}


std::vector<Route> RouteFinder::findRoutes(const MapCoordF& from, const MapCoordF& to, const std::function<bool ()>& is_canceled) const
{
	std::vector<Route> routes;
	auto start = cellAt(from);
	auto finish = cellAt(to);
	if (!findPassableCell(start) || !findPassableCell(finish))
		return routes;
	
	std::vector<float> penalties;
	auto const min_separation = std::max(2.5, 0.06 * from.distanceTo(to)) / cell_size;
	constexpr auto max_attempts = 5;
	for (int attempt = 0; attempt < max_attempts && int(routes.size()) < options.num_routes; ++attempt)
	{
		auto cells = search(start, finish, penalties, is_canceled);
		if (cells.empty())
			break;
		
		// A significant part must be far from other routes, which are marked by penalties.
		auto route = makeRoute(cells, from, to);
		auto num_cells = 0;
		auto num_new = 0;
		for (std::size_t i = 1; i < route.points.size(); ++i)
		{
			auto const& first = route.points[i - 1];
			auto const& last = route.points[i];
			auto const steps = std::max(1, int(first.distanceTo(last) / cell_size));
			for (int step = 0; step < steps; ++step)
			{
				auto const cell = cellAt(first + (last - first) * (double(step) / steps));
				if (!contains(cell.x, cell.y))
					continue;
				++num_cells;
				if (penalties.empty() || penalties[index(cell.x, cell.y)] == 1.0f)
					++num_new;
				// The simplified route may be at some distance from the original cells.
				cells.push_back(cell);
			}
		}
		auto const is_different = routes.empty() || num_new > 0.2 * num_cells;
		if (is_different)
		{
			if (!routes.empty() && route.time > options.max_ratio * routes.front().time)
				break;
			routes.push_back(std::move(route));
			if (int(routes.size()) == options.num_routes)
				break;
		}
		
		// Avoid the same corridor in the next search
		if (penalties.empty())
			penalties.resize(speeds.size(), 1.0f);
		auto const radius = int(std::ceil(min_separation));
		std::vector<std::size_t> corridor;
		auto last = Cell{ -radius, -radius };
		for (auto const& cell : cells)
		{
			// Skipping some cells for efficiency
			if (std::abs(cell.x - last.x) + std::abs(cell.y - last.y) < std::max(1, radius / 3))
				continue;
			last = cell;
			for (int y = std::max(0, cell.y - radius); y <= std::min(height - 1, cell.y + radius); ++y)
			{
				for (int x = std::max(0, cell.x - radius); x <= std::min(width - 1, cell.x + radius); ++x)
				{
					if (std::hypot(x - cell.x, y - cell.y) <= min_separation)
						corridor.push_back(index(x, y));
				}
			}
		}
		std::sort(begin(corridor), end(corridor));
		corridor.erase(std::unique(begin(corridor), end(corridor)), end(corridor));
		for (auto i : corridor)
			penalties[i] = std::min(3.0f, penalties[i] * 1.3f);
	}
	std::stable_sort(begin(routes), end(routes), [](const Route& a, const Route& b) { return a.time < b.time; });
	return routes;
}


}  // namespace OpenOrienteering
