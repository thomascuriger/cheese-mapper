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

#ifndef OPENORIENTEERING_MAP_DIFF_H
#define OPENORIENTEERING_MAP_DIFF_H

#include <memory>
#include <vector>

#include <QRectF>
#include <QString>

namespace OpenOrienteering {

class Map;
class Object;
class UndoStep;


/**
 * An object which is different in two versions of a map.
 */
struct MapDifference
{
	enum Type
	{
		Added,
		Removed,
		Changed
	};
	
	Type type;
	const Object* before;  ///< The object in the first map, nullptr for Added.
	const Object* after;   ///< The object in the second map, nullptr for Removed.
	QString part_name;     ///< The name of the map part of the relevant object.
	
	/** The area covered by the object(s), in map coordinates. */
	QRectF extent() const;
};


/**
 * Returns true if equal map coordinates represent the same position in both maps.
 */
bool haveSameCoordinates(const Map& first, const Map& second);


/**
 * Finds the different objects.
 * 
 * Objects don't have a permanent identity. That's why objects which are not
 * equal are matched by common points, or by symbol and distance.
 * Symbols are identified by number and name. Changes in the definition of
 * symbols, and moving objects to another map part, are not reported.
 */
std::vector<MapDifference> compareMaps(const Map& before, const Map& after);


struct MergeResult
{
	/// The changes to be applied. The member "before" refers to the target map.
	std::vector<MapDifference> changes;
	
	/// Changes of objects which were changed in another way in the target map.
	/// The member "before" refers to the target map. It is nullptr if the
	/// object was deleted there.
	std::vector<MapDifference> conflicts;
};

/**
 * Determines how to apply the changes between base and other to the target map.
 * 
 * \param base The common original version of the maps.
 */
MergeResult mergeChanges(const Map& target, const Map& base, const Map& other);


/**
 * Applies the differences to the target map.
 * 
 * The member "before" of the differences must refer to the target map, and
 * "after" must refer to the other map. Symbols which don't exist in the target
 * map are added.
 * 
 * Returns the undo step, or nullptr if there was nothing to do.
 */
std::unique_ptr<UndoStep> applyDifferences(Map& target, const Map& other, const std::vector<MapDifference>& differences);


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_DIFF_H
