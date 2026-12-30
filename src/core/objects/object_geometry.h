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

#ifndef OPENORIENTEERING_OBJECT_GEOMETRY_H
#define OPENORIENTEERING_OBJECT_GEOMETRY_H

#include <memory>

#include <Qt>

#include "core/map_coord.h"

namespace OpenOrienteering {

class Object;
class PathObject;


/**
 * Mirrors the object.
 * 
 * Qt::Horizontal swaps left and right, Qt::Vertical swaps top and bottom.
 * 
 * Texts stay readable: only their position is changed. The direction of lines
 * is reversed, so that one-sided line symbols such as cliffs are mirrored, too.
 */
void mirrorObject(Object& object, const MapCoordF& center, Qt::Orientation orientation);


/**
 * Creates a copy of the path which is parallel to the original.
 * 
 * For open paths, a positive distance (in mm on the map) creates the new path at
 * the right side, with regard to the direction of the path. Closed paths are
 * enlarged by a positive distance, and shrunk by a negative one. Holes behave
 * the other way round, so that the width of the area changes evenly.
 * 
 * Returns nullptr if there is no valid result, for example because the distance
 * is too large for shrinking a closed path.
 */
std::unique_ptr<PathObject> makeParallelPath(const PathObject& path, double distance);


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_OBJECT_GEOMETRY_H
