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

#include "layout_elements.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>

#include <QtGlobal>
#include <QLatin1String>
#include <QLocale>
#include <QRectF>

#include "core/map.h"
#include "core/map_coord.h"
#include "core/objects/object.h"
#include "core/objects/text_object.h"
#include "core/symbols/symbol.h"
#include "core/symbols/text_symbol.h"
#include "util/qr_code.h"


namespace OpenOrienteering {

namespace LayoutElements {

namespace {

std::unique_ptr<TextObject> makeText(const TextSymbol& symbol, const MapCoordF& anchor, const QString& text, TextObject::HorizontalAlignment h_align, TextObject::VerticalAlignment v_align)
{
	auto object = std::make_unique<TextObject>(&symbol);
	object->setAnchorPosition(anchor);
	object->setHorizontalAlignment(h_align);
	object->setVerticalAlignment(v_align);
	object->setText(text);
	return object;
}

/// Creates a closed rectangle.
MapCoordVector makeRectangle(const QRectF& rect)
{
	MapCoordVector coords = {
	    MapCoord(rect.topLeft()),
	    MapCoord(rect.topRight()),
	    MapCoord(rect.bottomRight()),
	    MapCoord(rect.bottomLeft()),
	    MapCoord(rect.topLeft())
	};
	coords.back().setClosePoint(true);
	coords.back().setHolePoint(true);
	return coords;
}

}  // namespace


double scaleBarSection(unsigned int scale_denominator, int num_sections, double max_length)
{
	auto const max_section = 0.001 * max_length * scale_denominator / qMax(1, num_sections);
	if (!(max_section > 0))
		return 0;
	auto const power = std::pow(10.0, std::floor(std::log10(max_section)));
	for (auto factor : { 5.0, 2.0 })
	{
		if (factor * power <= max_section * 1.000001)
			return factor * power;
	}
	return power;
}


Objects makeScaleBar(
        unsigned int scale_denominator,
        const MapCoordF& origin,
        double section_length,
        int num_sections,
        const Symbol& line_symbol,
        const TextSymbol& text_symbol )
{
	Objects objects;
	auto const section = 1000.0 * section_length / scale_denominator;  // mm on the map
	if (!(section > 0) || num_sections < 1)
		return objects;
	
	constexpr auto tick_length = 1.5;
	constexpr auto text_distance = 0.5;
	
	auto const end = origin + MapCoordF(section * num_sections, 0);
	objects.push_back(std::make_unique<PathObject>(&line_symbol, MapCoordVector { MapCoord(origin), MapCoord(end) }));
	auto const locale = QLocale();
	for (int i = 0; i <= num_sections; ++i)
	{
		auto const bottom = origin + MapCoordF(section * i, 0);
		auto const top = bottom - MapCoordF(0, tick_length);
		objects.push_back(std::make_unique<PathObject>(&line_symbol, MapCoordVector { MapCoord(bottom), MapCoord(top) }));
		
		auto text = locale.toString(section_length * i, 'g', 10);
		if (i == num_sections)
			text += QLatin1String(" m");
		objects.push_back(makeText(text_symbol, top - MapCoordF(0, text_distance), text, TextObject::AlignHCenter, TextObject::AlignBottom));
	}
	return objects;
}



std::vector<const Symbol*> legendSymbols(const Map& map)
{
	std::vector<const Symbol*> symbols;
	std::vector<bool> in_use(std::size_t(map.getNumSymbols()), false);
	if (map.getNumObjects() > 0)
		map.determineSymbolsInUse(in_use);
	for (int i = 0; i < map.getNumSymbols(); ++i)
	{
		auto const* symbol = map.getSymbol(i);
		// The closure of the symbols in use includes the elements of combined symbols.
		if (in_use[std::size_t(i)]
		    && !symbol->isHidden()
		    && !symbol->isHelperSymbol()
		    && symbol->getType() != Symbol::Text
		    && map.existsObjectWithSymbol(symbol))
			symbols.push_back(symbol);
	}
	std::stable_sort(begin(symbols), end(symbols), Symbol::lessByNumber);
	return symbols;
}


Objects makeLegend(
        const Map& map,
        const std::vector<const Symbol*>& symbols,
        const MapCoordF& origin,
        int num_columns,
        const TextSymbol& text_symbol )
{
	Objects objects;
	if (symbols.empty())
		return objects;
	
	constexpr auto sample_width  = 8.0;
	constexpr auto sample_height = 4.0;
	constexpr auto spacing       = 2.0;
	
	auto const text_height = text_symbol.getFontSize();
	auto const line_height = qMax(sample_height, text_height) + spacing;
	auto const num_symbols = int(symbols.size());
	num_columns = qBound(1, num_columns, num_symbols);
	auto const num_rows = (num_symbols + num_columns - 1) / num_columns;
	
	auto left = origin.x();
	auto column_width = 0.0;
	for (int i = 0; i < num_symbols; ++i)
	{
		auto const row = i % num_rows;
		if (row == 0 && i > 0)
		{
			left += column_width + 2 * spacing;
			column_width = 0;
		}
		
		auto const* symbol = symbols[std::size_t(i)];
		auto const center_y = origin.y() + (row + 0.5) * line_height;
		auto const contained_types = symbol->getContainedTypes();
		if (symbol->getType() == Symbol::Point)
		{
			auto point = std::make_unique<PointObject>(symbol);
			point->setPosition(MapCoordF(left + 0.5 * sample_width, center_y));
			objects.push_back(std::move(point));
		}
		else if (contained_types & Symbol::Area)
		{
			objects.push_back(std::make_unique<PathObject>(symbol, makeRectangle({left, center_y - 0.5 * sample_height, sample_width, sample_height})));
		}
		else
		{
			objects.push_back(std::make_unique<PathObject>(symbol, MapCoordVector { MapCoord(left, center_y), MapCoord(left + sample_width, center_y) }));
		}
		
		auto name = map.translate(symbol->getName());
		auto text = makeText(text_symbol, MapCoordF(left + sample_width + spacing, center_y), name, TextObject::AlignLeft, TextObject::AlignVCenter);
		text->update();
		column_width = qMax(column_width, sample_width + spacing + text->getExtent().width());
		objects.push_back(std::move(text));
	}
	return objects;
}



Objects makeQrCode(const QByteArray& data, const MapCoordF& origin, double width, const Symbol& area_symbol)
{
	Objects objects;
	auto const code = QrCode(data);
	if (!code.isValid() || !(width > 0))
		return objects;
	
	// A single object with a rectangle for each horizontal run of dark modules.
	// Neighbouring rectangles must share exactly the same (rounded) boundary.
	auto const position = [&](int i) { return 0.001 * qRound(1000 * width * i / code.size()); };
	MapCoordVector coords;
	for (int y = 0; y < code.size(); ++y)
	{
		for (int x = 0; x < code.size(); ++x)
		{
			if (!code.isDark(x, y))
				continue;
			auto const start = x;
			while (x < code.size() && code.isDark(x, y))
				++x;
			auto const offset = MapCoordF(MapCoord(origin));
			auto const rect = makeRectangle({offset + MapCoordF(position(start), position(y)), offset + MapCoordF(position(x), position(y + 1))});
			coords.insert(end(coords), begin(rect), end(rect));
		}
	}
	objects.push_back(std::make_unique<PathObject>(&area_symbol, std::move(coords)));
	return objects;
}


}  // namespace LayoutElements

}  // namespace OpenOrienteering
