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

#ifndef OPENORIENTEERING_OBJECT_CHECKS_H
#define OPENORIENTEERING_OBJECT_CHECKS_H

#include <memory>
#include <vector>

#include <QFlags>

#include "core/map_coord.h"
#include "core/path_coord.h"

namespace OpenOrienteering {

class Map;
class MapPart;
class Object;
class Symbol;
class UndoStep;


/**
 * Returns half of the width of the symbol's widest line, in mm on the map.
 */
double halfLineWidth(const Symbol& symbol);


/**
 * A single finding of findObjectProblems().
 */
struct ObjectProblem
{
	enum Type
	{
		InvalidGeometry  = 0x01,  ///< The object has too few points, or no extent.
		AreaTooSmall     = 0x02,  ///< The area is below the symbol's minimum area.
		LineTooShort     = 0x04,  ///< The line is below the symbol's minimum length.
		Duplicate        = 0x08,  ///< The object is identical to another one.
		SelfIntersection = 0x10,  ///< The boundary of an area crosses itself.
		Undershoot       = 0x20,  ///< A line ends shortly before another line.
		Overshoot        = 0x40,  ///< A line ends shortly after crossing another line.
		GapTooSmall      = 0x80,  ///< The gap to another object is too small.
	};
	Q_DECLARE_FLAGS(Types, Type)
	
	Type type;
	Object* object;          ///< The object which has got the problem.
	Object* other;           ///< The other object which is involved, or nullptr.
	MapCoordF position;      ///< The location of the problem.
	double value    = 0;     ///< The actual size: mm, or mm² for areas.
	double required = 0;     ///< The required size: mm, or mm² for areas.
	
	// Details for Undershoot and Overshoot
	std::vector<int>::size_type part_index = 0;  ///< The index of the path part.
	bool at_start = false;                       ///< True for the first, false for the last point.
	PathCoord::length_type length = 0;           ///< Overshoot: The location of the crossing on the path.
	
	/** Returns true if fixObjectProblems() is able to handle this type. */
	static bool isFixable(Type type);
};

/**
 * The parameters of findObjectProblems().
 */
struct ObjectCheckOptions
{
	ObjectProblem::Types types = ObjectProblem::Types{ObjectProblem::InvalidGeometry}
	                             | ObjectProblem::AreaTooSmall
	                             | ObjectProblem::LineTooShort
	                             | ObjectProblem::Duplicate
	                             | ObjectProblem::SelfIntersection;
	double end_tolerance = 0.25;  ///< Maximum length of undershoots and overshoots, in mm on the map.
	double minimum_gap   = 0.15;  ///< Minimum gap between objects, in mm on the map.
};


/**
 * Checks the objects of a map part for legibility and geometry problems.
 * 
 * Hidden symbols and helper symbols are ignored. Line ends and gaps are checked
 * only between symbols which have the same dominant color, because lines of
 * different colors, such as contour lines and paths, are independent of each
 * other. Objects which touch or cross each other do not have a gap.
 */
std::vector<ObjectProblem> findObjectProblems(MapPart& part, const ObjectCheckOptions& options);


/**
 * Fixes the given problems where this is possible.
 * 
 * Duplicates and invalid objects are deleted. Undershoots are extended to the
 * other line, overshoots are cut off. Objects with protected symbols are not
 * modified. The problems must be fresh, i.e. the objects must not have been
 * modified since the call to findObjectProblems().
 * 
 * Returns an undo step, or nullptr if nothing was changed.
 */
std::unique_ptr<UndoStep> fixObjectProblems(Map& map, MapPart& part, const std::vector<ObjectProblem>& problems);


}  // namespace OpenOrienteering

// Must be in the global namespace, so that it does not hide other operators.
Q_DECLARE_OPERATORS_FOR_FLAGS(OpenOrienteering::ObjectProblem::Types)

#endif // OPENORIENTEERING_OBJECT_CHECKS_H
