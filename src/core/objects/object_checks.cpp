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

#include "object_checks.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

#include <QtGlobal>
#include <QtMath>
#include <QPointF>
#include <QRectF>

#include "core/map.h"
#include "core/map_part.h"
#include "core/virtual_path.h"
#include "core/objects/object.h"
#include "core/symbols/combined_symbol.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/symbol.h"
#include "undo/object_undo.h"
#include "undo/undo.h"


namespace OpenOrienteering {

namespace {

/// Below this distance (in mm), lines are regarded as connected.
/// This accounts for the approximation of curves by straight segments.
constexpr double connected_distance = 0.02;


/// A straight piece of an object's outline.
struct Segment
{
	MapCoordF a;
	MapCoordF b;
	PathCoord::length_type clen_a;
	PathCoord::length_type clen_b;
	int object;            // index in the list of objects
	std::size_t part;      // index of the path part
};


double cross(const MapCoordF& a, const MapCoordF& b)
{
	return a.x() * b.y() - a.y() * b.x();
}


/// Finds the point where two segments properly cross each other.
/// Segments which only touch, or which are collinear, do not cross.
bool findCrossing(const Segment& s, const Segment& t, double& param_s)
{
	auto const ds = MapCoordF(s.b - s.a);
	auto const dt = MapCoordF(t.b - t.a);
	auto const c1 = cross(ds, MapCoordF(t.a - s.a));
	auto const c2 = cross(ds, MapCoordF(t.b - s.a));
	auto const c3 = cross(dt, MapCoordF(s.a - t.a));
	auto const c4 = cross(dt, MapCoordF(s.b - t.a));
	if (!(((c1 > 0 && c2 < 0) || (c1 < 0 && c2 > 0))
	      && ((c3 > 0 && c4 < 0) || (c3 < 0 && c4 > 0))))
		return false;
	
	param_s = c3 / (c3 - c4);
	return true;
}


double distanceToSegment(const MapCoordF& p, const Segment& s, MapCoordF& closest)
{
	auto const d = MapCoordF(s.b - s.a);
	auto const length_sq = d.lengthSquared();
	auto const param = length_sq > 0
	                   ? qBound(0.0, MapCoordF::dotProduct(MapCoordF(p - s.a), d) / length_sq, 1.0)
	                   : 0.0;
	closest = MapCoordF(s.a + param * d);
	return closest.distanceTo(p);
}


double distanceOfSegments(const Segment& s, const Segment& t, MapCoordF& position)
{
	double param;
	if (findCrossing(s, t, param))
	{
		position = MapCoordF(s.a + param * MapCoordF(s.b - s.a));
		return 0;
	}
	
	auto distance = std::numeric_limits<double>::max();
	auto const update = [&](const MapCoordF& point, const Segment& segment) {
		MapCoordF closest;
		auto const d = distanceToSegment(point, segment, closest);
		if (d < distance)
		{
			distance = d;
			position = MapCoordF(0.5 * MapCoordF(point + closest));
		}
	};
	update(s.a, t);
	update(s.b, t);
	update(t.a, s);
	update(t.b, s);
	return distance;
}


void appendSegments(const PathObject& path, int object_index, std::vector<Segment>& out)
{
	for (std::size_t p = 0; p < path.parts().size(); ++p)
	{
		auto const& path_coords = path.parts()[p].path_coords;
		for (std::size_t i = 1; i < path_coords.size(); ++i)
		{
			auto const& a = path_coords[i-1];
			auto const& b = path_coords[i];
			if (a.pos != b.pos)
				out.push_back({a.pos, b.pos, a.clen, b.clen, object_index, p});
		}
	}
}


/**
 * A spatial index for segments.
 */
class SegmentGrid
{
public:
	SegmentGrid(const std::vector<Segment>& segments, double cell_size)
	: segments(segments)
	, cell_size(cell_size)
	{
		for (std::size_t i = 0; i < segments.size(); ++i)
		{
			forEachCell(segments[i], 0, [this, i](qint64 key) {
				auto& cell = cells[key];
				if (cell.empty() || cell.back() != i)
					cell.push_back(i);
			});
		}
	}
	
	/// Calls the function for all segments which might be closer than distance.
	/// The function may be called more than once for the same segment.
	template <class Function>
	void forEachNear(const Segment& segment, double distance, Function function) const
	{
		forEachCell(segment, distance, [this, &function](qint64 key) {
			auto const cell = cells.find(key);
			if (cell == cells.end())
				return;
			for (auto i : cell->second)
				function(segments[i]);
		});
	}
	
private:
	/// Calls the function for the cells along the segment.
	/// Long segments are split, in order not to visit their whole bounding box.
	template <class Function>
	void forEachCell(const Segment& s, double margin, Function function) const
	{
		auto const d = MapCoordF(s.b - s.a);
		auto const pieces = qMax(1, qCeil(d.length() / cell_size));
		for (int i = 0; i < pieces; ++i)
		{
			auto const p = MapCoordF(s.a + (double(i) / pieces) * d);
			auto const q = MapCoordF(s.a + (double(i+1) / pieces) * d);
			auto const left   = qFloor((qMin(p.x(), q.x()) - margin) / cell_size);
			auto const right  = qFloor((qMax(p.x(), q.x()) + margin) / cell_size);
			auto const top    = qFloor((qMin(p.y(), q.y()) - margin) / cell_size);
			auto const bottom = qFloor((qMax(p.y(), q.y()) + margin) / cell_size);
			for (auto x = left; x <= right; ++x)
			{
				for (auto y = top; y <= bottom; ++y)
					function(qint64(x) * (qint64(1) << 32) + y);
			}
		}
	}
	
	const std::vector<Segment>& segments;
	double const cell_size;
	std::unordered_map<qint64, std::vector<std::size_t>> cells;
};


bool isLine(const Symbol& symbol)
{
	auto const types = symbol.getContainedTypes();
	return (types & Symbol::Line) && !(types & Symbol::Area);
}


bool hasInvalidGeometry(const PathObject& path)
{
	auto const min_size = isLine(*path.getSymbol()) ? 2u : 3u;
	return path.parts().empty()
	       || std::any_of(begin(path.parts()), end(path.parts()), [min_size](const PathPart& part) {
		return part.size() < min_size || part.length() <= 0;
	});
}


/// Finds the first self-intersection.
bool findSelfIntersection(const PathObject& path, MapCoordF& position)
{
	std::vector<Segment> segments;
	appendSegments(path, 0, segments);
	std::sort(begin(segments), end(segments), [](const Segment& s, const Segment& t) {
		return qMin(s.a.x(), s.b.x()) < qMin(t.a.x(), t.b.x());
	});
	for (auto s = begin(segments); s != end(segments); ++s)
	{
		auto const right = qMax(s->a.x(), s->b.x());
		for (auto t = std::next(s); t != end(segments) && qMin(t->a.x(), t->b.x()) <= right; ++t)
		{
			double param;
			if (findCrossing(*s, *t, param))
			{
				position = MapCoordF(s->a + param * MapCoordF(s->b - s->a));
				return true;
			}
		}
	}
	return false;
}


void findDuplicates(const std::vector<Object*>& objects, std::vector<ObjectProblem>& out)
{
	using Key = std::pair<const Symbol*, std::pair<qint64, std::size_t>>;
	std::map<Key, std::vector<Object*>> candidates;
	for (auto* object : objects)
	{
		auto const& coords = object->getRawCoordinateVector();
		if (coords.empty())
			continue;
		auto const position = qint64(coords.front().nativeX()) * (qint64(1) << 32) + coords.front().nativeY();
		auto& others = candidates[{object->getSymbol(), {position, coords.size()}}];
		auto const original = std::find_if(begin(others), end(others), [object](const Object* other) {
			return object->equals(other, false) && object->tags() == other->tags();
		});
		if (original != end(others))
			out.push_back({ObjectProblem::Duplicate, object, *original, MapCoordF(coords.front())});
		else
			others.push_back(object);
	}
}


void findBadLineEnds(
        const std::vector<Object*>& objects,
        const std::vector<Segment>& segments,
        const SegmentGrid& grid,
        const ObjectCheckOptions& options,
        std::vector<ObjectProblem>& out)
{
	auto const tolerance = options.end_tolerance;
	auto const check_end = [&](int index, std::size_t part_index, bool at_start) {
		auto* object = objects[std::size_t(index)];
		auto const* color = object->getSymbol()->guessDominantColor();
		auto const& path_coords = object->asPath()->parts()[part_index].path_coords;
		auto const total = path_coords.back().clen;
		auto const end = at_start ? path_coords.front().pos : path_coords.back().pos;
		auto const is_relevant = [&](const Segment& segment) {
			return segment.object != index
			       && objects[std::size_t(segment.object)]->getSymbol()->guessDominantColor() == color;
		};
		
		// The closest other line
		auto distance = std::numeric_limits<double>::max();
		auto const* other = static_cast<const Segment*>(nullptr);
		grid.forEachNear({end, end, 0, 0, index, part_index}, tolerance, [&](const Segment& segment) {
			if (!is_relevant(segment))
				return;
			MapCoordF closest;
			auto const d = distanceToSegment(end, segment, closest);
			if (d < distance)
			{
				distance = d;
				other = &segment;
			}
		});
		if (!other || distance > tolerance || distance <= connected_distance)
			return;
		
		// The crossing which is next to the end of this line
		auto overshoot = std::numeric_limits<double>::max();
		auto problem = ObjectProblem{ObjectProblem::Undershoot, object, objects[std::size_t(other->object)], end, distance};
		problem.part_index = part_index;
		problem.at_start = at_start;
		auto const check_segment = [&](std::size_t i) {
			auto const& a = path_coords[i-1];
			auto const& b = path_coords[i];
			auto const segment = Segment{a.pos, b.pos, a.clen, b.clen, index, part_index};
			grid.forEachNear(segment, 0, [&](const Segment& candidate) {
				double param;
				if (!is_relevant(candidate) || !findCrossing(segment, candidate, param))
					return;
				auto const clen = a.clen + PathCoord::length_type(param) * (b.clen - a.clen);
				auto const length = double(at_start ? clen : (total - clen));
				// The remaining line must be longer than the piece to be cut off.
				if (length < overshoot && length <= tolerance && 2 * length < double(total))
				{
					overshoot = length;
					problem.type = ObjectProblem::Overshoot;
					problem.other = objects[std::size_t(candidate.object)];
					problem.value = length;
					problem.length = clen;
				}
			});
		};
		if (at_start)
		{
			for (std::size_t i = 1; i < path_coords.size() && double(path_coords[i-1].clen) <= tolerance; ++i)
				check_segment(i);
		}
		else
		{
			for (auto i = path_coords.size() - 1; i > 0 && double(total - path_coords[i].clen) <= tolerance; --i)
				check_segment(i);
		}
		out.push_back(problem);
	};
	
	auto last_object = -1;
	for (auto const& segment : segments)
	{
		if (segment.object == last_object)
			continue;
		last_object = segment.object;
		
		auto const* object = objects[std::size_t(segment.object)];
		if (!isLine(*object->getSymbol()) || !object->getSymbol()->guessDominantColor())
			continue;
		auto const& parts = object->asPath()->parts();
		for (std::size_t p = 0; p < parts.size(); ++p)
		{
			if (parts[p].isClosed() || parts[p].path_coords.size() < 2)
				continue;
			check_end(segment.object, p, true);
			check_end(segment.object, p, false);
		}
	}
}


void findSmallGaps(
        const std::vector<Object*>& objects,
        const std::vector<Segment>& segments,
        const SegmentGrid& grid,
        const ObjectCheckOptions& options,
        std::vector<ObjectProblem>& out)
{
	struct Properties
	{
		const MapColor* color;
		double half_width;
	};
	std::vector<Properties> properties;
	properties.reserve(objects.size());
	auto max_half_width = 0.0;
	for (auto const* object : objects)
	{
		auto const* symbol = object->getSymbol();
		properties.push_back({symbol->guessDominantColor(), halfLineWidth(*symbol)});
		max_half_width = qMax(max_half_width, properties.back().half_width);
	}
	
	struct Gap
	{
		double distance;
		MapCoordF position;
	};
	std::map<std::pair<int, int>, Gap> gaps;
	for (auto const& segment : segments)
	{
		auto const& own = properties[std::size_t(segment.object)];
		if (!own.color)
			continue;
		auto const search_distance = options.minimum_gap + own.half_width + max_half_width;
		grid.forEachNear(segment, search_distance, [&](const Segment& other) {
			// Visit each pair just once.
			if (other.object <= segment.object)
				return;
			auto const& others = properties[std::size_t(other.object)];
			if (others.color != own.color)
				return;
			MapCoordF position;
			auto const distance = distanceOfSegments(segment, other, position);
			if (distance >= options.minimum_gap + own.half_width + others.half_width)
				return;
			auto const gap = gaps.insert({{segment.object, other.object}, {distance, position}}).first;
			if (distance < gap->second.distance)
				gap->second = {distance, position};
		});
	}
	
	for (auto const& item : gaps)
	{
		auto const first  = std::size_t(item.first.first);
		auto const second = std::size_t(item.first.second);
		auto const gap = item.second.distance - properties[first].half_width - properties[second].half_width;
		// Without a visible gap, the objects are drawn as connected.
		if (item.second.distance > connected_distance && gap > 0.001)
			out.push_back({ObjectProblem::GapTooSmall, objects[first], objects[second], item.second.position, gap, options.minimum_gap});
	}
}

}  // namespace



double halfLineWidth(const Symbol& symbol)
{
	switch (symbol.getType())
	{
	case Symbol::Line:
		return 0.0005 * symbol.asLine()->getLineWidth();
	case Symbol::Combined:
		{
			auto const* combined = symbol.asCombined();
			auto width = 0.0;
			for (int i = 0; i < combined->getNumParts(); ++i)
			{
				if (auto const* part = combined->getPart(i))
					width = qMax(width, halfLineWidth(*part));
			}
			return width;
		}
	default:
		return 0;
	}
}



// static
bool ObjectProblem::isFixable(Type type)
{
	return type == InvalidGeometry
	       || type == Duplicate
	       || type == Undershoot
	       || type == Overshoot;
}



std::vector<ObjectProblem> findObjectProblems(MapPart& part, const ObjectCheckOptions& options)
{
	std::vector<ObjectProblem> problems;
	
	std::vector<Object*> objects;
	objects.reserve(std::size_t(part.getNumObjects()));
	for (int i = 0; i < part.getNumObjects(); ++i)
	{
		auto* object = part.getObject(i);
		auto const* symbol = object->getSymbol();
		if (symbol && !symbol->isHidden() && !symbol->isHelperSymbol())
			objects.push_back(object);
	}
	
	// Checks of single objects
	std::vector<Segment> segments;
	auto const need_segments = bool(options.types & (ObjectProblem::Undershoot | ObjectProblem::Overshoot | ObjectProblem::GapTooSmall));
	for (std::size_t i = 0; i < objects.size(); ++i)
	{
		auto* object = objects[i];
		if (object->getType() != Object::Path)
			continue;
		
		auto const* path = object->asPath();
		path->update();
		auto const* symbol = path->getSymbol();
		auto const& coords = path->getRawCoordinateVector();
		
		if (hasInvalidGeometry(*path))
		{
			if (options.types.testFlag(ObjectProblem::InvalidGeometry))
				problems.push_back({ObjectProblem::InvalidGeometry, object, nullptr, coords.empty() ? MapCoordF{} : MapCoordF(coords.front())});
			continue;
		}
		
		auto const position = MapCoordF(path->getExtent().center());
		if (isLine(*symbol))
		{
			if (options.types.testFlag(ObjectProblem::LineTooShort) && path->isLineTooShort())
				problems.push_back({ObjectProblem::LineTooShort, object, nullptr, position, path->getPaperLength(), 0.001 * symbol->getMinimumLength()});
		}
		else
		{
			if (options.types.testFlag(ObjectProblem::AreaTooSmall) && path->isAreaTooSmall())
				problems.push_back({ObjectProblem::AreaTooSmall, object, nullptr, position, path->calculatePaperArea(), 0.001 * symbol->getMinimumArea()});
			
			MapCoordF crossing;
			if (options.types.testFlag(ObjectProblem::SelfIntersection) && findSelfIntersection(*path, crossing))
				problems.push_back({ObjectProblem::SelfIntersection, object, nullptr, crossing});
		}
		
		if (need_segments)
			appendSegments(*path, int(i), segments);
	}
	
	// Checks of relations between objects
	if (options.types.testFlag(ObjectProblem::Duplicate))
		findDuplicates(objects, problems);
	
	if (need_segments)
	{
		SegmentGrid grid(segments, 1.0);
		if (options.types & (ObjectProblem::Undershoot | ObjectProblem::Overshoot))
		{
			std::vector<ObjectProblem> line_ends;
			findBadLineEnds(objects, segments, grid, options, line_ends);
			std::copy_if(begin(line_ends), end(line_ends), std::back_inserter(problems), [&options](const ObjectProblem& problem) {
				return options.types.testFlag(problem.type);
			});
		}
		if (options.types.testFlag(ObjectProblem::GapTooSmall))
			findSmallGaps(objects, segments, grid, options, problems);
	}
	
	return problems;
}



std::unique_ptr<UndoStep> fixObjectProblems(Map& map, MapPart& part, const std::vector<ObjectProblem>& problems)
{
	auto const part_index = map.findPartIndex(&part);
	
	// Objects to be deleted don't need any other fix.
	std::set<Object*> to_be_deleted;
	std::vector<const ObjectProblem*> line_ends;
	for (auto const& problem : problems)
	{
		if (problem.object->getSymbol()->isProtected())
			continue;
		if (problem.type == ObjectProblem::InvalidGeometry || problem.type == ObjectProblem::Duplicate)
			to_be_deleted.insert(problem.object);
		else if (problem.type == ObjectProblem::Undershoot || problem.type == ObjectProblem::Overshoot)
			line_ends.push_back(&problem);
	}
	line_ends.erase(std::remove_if(begin(line_ends), end(line_ends), [&](const ObjectProblem* problem) {
		return to_be_deleted.find(problem->object) != end(to_be_deleted);
	}), end(line_ends));
	
	std::map<Object*, std::unique_ptr<Object>> originals;
	auto const remember = [&originals](Object* object) {
		auto& original = originals[object];
		if (!original)
			original.reset(object->duplicate());
	};
	
	// Cut off the overshoots, handling both ends of a path part at once
	struct Range { PathCoord::length_type start; PathCoord::length_type end; };
	std::map<std::pair<PathObject*, std::size_t>, Range> ranges;
	for (auto const* problem : line_ends)
	{
		if (problem->type != ObjectProblem::Overshoot)
			continue;
		auto* path = problem->object->asPath();
		auto const& path_part = path->parts()[problem->part_index];
		auto& range = ranges.insert({{path, problem->part_index}, {0, path_part.length()}}).first->second;
		(problem->at_start ? range.start : range.end) = problem->length;
	}
	for (auto const& item : ranges)
	{
		if (item.second.start >= item.second.end)
			continue;
		auto* path = item.first.first;
		remember(path);
		path->changePathBounds(item.first.second, item.second.start, item.second.end);
		path->update();
	}
	
	// Extend the undershoots
	for (auto const* problem : line_ends)
	{
		if (problem->type != ObjectProblem::Undershoot)
			continue;
		auto* path = problem->object->asPath();
		auto const* other = problem->other->asPath();
		path->update();
		other->update();
		auto const& path_part = path->parts()[problem->part_index];
		auto const index = problem->at_start ? path_part.first_index : path_part.last_index;
		auto const end = MapCoordF(path->getCoordinate(index));
		auto const closest = other->findClosestPointTo(end);
		// The other line may have been extended to this one already.
		if (closest.distance_squared <= connected_distance * connected_distance)
			continue;
		
		remember(path);
		auto const offset = MapCoord(closest.path_coord.pos) - MapCoord(end);
		auto const move = [path, offset](MapCoordVector::size_type i) {
			auto coord = path->getCoordinate(i);
			coord.setNativeX(coord.nativeX() + offset.nativeX());
			coord.setNativeY(coord.nativeY() + offset.nativeY());
			path->setCoordinate(i, coord);
		};
		// Move the adjacent curve handle, too, in order to keep the direction.
		auto const handle = problem->at_start ? index + 1 : index - 1;
		auto const has_handle = path->isCurveHandle(handle);
		move(index);
		if (has_handle)
			move(handle);
		path->update();
	}
	
	auto undo_step = std::make_unique<CombinedUndoStep>(&map);
	if (!originals.empty())
	{
		auto* replace_step = new ReplaceObjectsUndoStep(&map);
		replace_step->setPartIndex(part_index);
		for (auto& item : originals)
			replace_step->addObject(part.findObjectIndex(item.first), item.second.release());
		undo_step->push(replace_step);
	}
	if (!to_be_deleted.empty())
	{
		auto* add_step = new AddObjectsUndoStep(&map);
		add_step->setPartIndex(part_index);
		for (auto* object : to_be_deleted)
			add_step->addObject(part.findObjectIndex(object), object);
		add_step->removeContainedObjects(false);
		undo_step->push(add_step);
	}
	
	if (undo_step->getNumSubSteps() == 0)
		return {};
	
	map.setObjectsDirty();
	return std::unique_ptr<UndoStep>(std::move(undo_step));
}


}  // namespace OpenOrienteering
