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

#ifndef OPENORIENTEERING_LAYOUT_ELEMENTS_H
#define OPENORIENTEERING_LAYOUT_ELEMENTS_H

#include <memory>
#include <vector>

#include <QByteArray>
#include <QString>

namespace OpenOrienteering {

class Map;
class MapCoordF;
class Object;
class Symbol;
class TextSymbol;


/**
 * Functions which create regular map objects for the map layout.
 */
namespace LayoutElements {

using Objects = std::vector<std::unique_ptr<Object>>;


/**
 * Returns the length of a section of the scale bar, in meters.
 * 
 * The result is 1, 2, or 5 times a power of 10. With this length, the scale bar
 * is not longer than the given length (in mm).
 */
double scaleBarSection(unsigned int scale_denominator, int num_sections, double max_length);

/**
 * Creates a scale bar.
 * 
 * \param origin The left end of the line
 * \param section_length The length of a section, in meters
 */
Objects makeScaleBar(
        unsigned int scale_denominator,
        const MapCoordF& origin,
        double section_length,
        int num_sections,
        const Symbol& line_symbol,
        const TextSymbol& text_symbol );


/**
 * Returns the symbols which are in use in the map, sorted by number.
 * 
 * Hidden symbols, helper symbols, and text symbols are omitted.
 */
std::vector<const Symbol*> legendSymbols(const Map& map);

/**
 * Creates a legend.
 * 
 * \param origin The top left corner
 */
Objects makeLegend(
        const Map& map,
        const std::vector<const Symbol*>& symbols,
        const MapCoordF& origin,
        int num_columns,
        const TextSymbol& text_symbol );


/**
 * Creates a QR code.
 * 
 * Returns an empty list if the data is too long.
 * 
 * \param origin The top left corner, not including the quiet zone
 * \param width The width of the code in mm, not including the quiet zone
 */
Objects makeQrCode(const QByteArray& data, const MapCoordF& origin, double width, const Symbol& area_symbol);


}  // namespace LayoutElements

}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_LAYOUT_ELEMENTS_H
