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

#include "object_geometry.h"

#include <algorithm>
#include <cstddef>
#include <iterator>

#include <QtGlobal>
#include <QtMath>
#include <QTransform>

#include "core/path_coord.h"
#include "core/virtual_path.h"
#include "core/objects/object.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/symbol.h"


namespace OpenOrienteering {

namespace {

/// Returns the signed area. It is positive for paths which are clockwise on the screen.
double signedArea(const PathCoordVector& path_coords)
{
	auto area = 0.0;
	for (std::size_t i = 1; i < path_coords.size(); ++i)
	{
		auto const& a = path_coords[i-1].pos;
		auto const& b = path_coords[i].pos;
		area += a.x() * b.y() - b.x() * a.y();
	}
	return area / 2;
}

}  // namespace



void mirrorObject(Object& object, const MapCoordF& center, Qt::Orientation orientation)
{
	QTransform transform;
	transform.translate(center.x(), center.y());
	if (orientation == Qt::Horizontal)
		transform.scale(-1, 1);
	else
		transform.scale(1, -1);
	transform.translate(-center.x(), -center.y());
	object.transform(transform);
	
	auto const* symbol = object.getSymbol();
	switch (object.getType())
	{
	case Object::Path:
		if (!symbol || symbol->getContainedTypes() & Symbol::Line)
			object.asPath()->reverse();
		if (symbol && symbol->hasRotatableFillPattern())
			object.setRotation(-object.getRotation());
		break;
	case Object::Point:
		if (symbol && symbol->isRotatable())
			object.setRotation(orientation == Qt::Horizontal ? -object.getRotation() : M_PI - object.getRotation());
		break;
	case Object::Text:
		break;
	}
}



std::unique_ptr<PathObject> makeParallelPath(const PathObject& path, double distance)
{
	path.update();
	
	std::unique_ptr<PathObject> result(path.duplicate());
	result->clearCoordinates();
	
	for (std::size_t p = 0; p < path.parts().size(); ++p)
	{
		// LineSymbol::shiftCoordinates() expects a path which starts at index 0.
		PathObject part_object { path.parts()[p] };
		part_object.updatePathCoords();
		auto const& part = part_object.parts().front();
		if (part.size() < 2)
			return {};
		
		auto shift = distance;
		auto const area = signedArea(part.path_coords);
		if (part.isClosed())
		{
			// The right side of a clockwise path is the inner side.
			if (area > 0)
				shift = -shift;
			// The first part is the outer boundary, all others are holes.
			if (p > 0)
				shift = -shift;
		}
		
		MapCoordVector coords;
		MapCoordVectorF coords_f;
		LineSymbol::shiftCoordinates(part, shift, 0.0, LineSymbol::MiterJoin, coords, coords_f);
		if (coords.size() < 2)
			return {};
		for (std::size_t i = 0; i < coords.size(); ++i)
		{
			coords[i].setX(coords_f[i].x());
			coords[i].setY(coords_f[i].y());
		}
		if (part.isClosed())
		{
			auto& last = coords.back();
			last.setNativeX(coords.front().nativeX());
			last.setNativeY(coords.front().nativeY());
			last.setClosePoint(true);
		}
		coords.back().setHolePoint(true);
		
		PathObject shifted { path.getSymbol(), coords };
		shifted.updatePathCoords();
		if (part.isClosed())
		{
			// A path which was shrunk too much is turned inside out, once or twice.
			// After two times, the direction is right, but all points are too
			// close to the original path.
			auto const& new_path_coords = shifted.parts().front().path_coords;
			auto const min_distance_sq = 0.98 * distance * distance;
			auto const has_valid_point = std::any_of(begin(new_path_coords), end(new_path_coords), [&](const PathCoord& path_coord) {
				return part_object.findClosestPointTo(path_coord.pos).distance_squared >= min_distance_sq;
			});
			if ((signedArea(new_path_coords) > 0) != (area > 0) || !has_valid_point)
			{
				if (p == 0)
					return {};
				continue;  // The hole is closed.
			}
		}
		result->appendPath(&shifted);
	}
	
	if (result->parts().empty())
		return {};
	
	result->setOutputDirty();
	return result;
}


}  // namespace OpenOrienteering
