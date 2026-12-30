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

#ifndef OPENORIENTEERING_COURSE_LAYER_H
#define OPENORIENTEERING_COURSE_LAYER_H

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include <QHash>
#include <QRectF>
#include <QString>
#include <QStringList>

#include "core/courses/course_setting.h"

class QColor;
class QPainter;

namespace OpenOrienteering {

class AreaSymbol;
class LineSymbol;
class Map;
class MapCoordF;
class Object;
class RenderConfig;
class Symbol;


/**
 * Draws controls, courses and control descriptions on top of the map.
 * 
 * The layer uses the symbol set "Course Design". It is independent from the
 * symbols, colors and objects of the map.
 */
class CourseLayer
{
public:
	/// The number of different colors for routes
	static constexpr int num_route_colors = 3;
	
	static QColor routeColor(int rank);
	
	/// The width and height of the boxes of the control description, in mm
	static constexpr double box_size = 6.0;
	
	CourseLayer();
	~CourseLayer();
	CourseLayer(const CourseLayer&) = delete;
	CourseLayer& operator=(const CourseLayer&) = delete;
	
	/** Returns false if the symbol set is not available. */
	bool isValid() const { return valid; }
	
	/** Creates the objects for the given view. */
	void update(const CourseSetting& setting, const CourseView& view, unsigned int scale_denominator);
	
	/**
	 * Creates the objects for a control description, for printing it separately.
	 * 
	 * An index of -1 selects all controls. The description starts at the origin
	 * of the coordinate system. Returns its area, or an empty rectangle.
	 */
	QRectF showDescription(const CourseSetting& setting, int index, int variation, unsigned int scale_denominator);
	
	void draw(QPainter* painter, const RenderConfig& config);
	
	/** Returns the internal map, with symbols and objects. */
	Map& map() { return *layer_map; }
	
	/** Returns the symbol from the symbol set, or nullptr. */
	const Symbol* symbol(const QString& number) const { return symbols.value(number); }
	
	/** Returns the symbols for a column (C to H) of the control description. */
	std::vector<const Symbol*> descriptionSymbols(int column) const;
	
	/** Returns the radius of the control circle, in mm on the map. */
	static double controlRadius(const CourseSetting& setting);
	
	/** Returns the size of the control description for the given number of items. */
	static QRectF descriptionRect(const MapCoordF& top_left, const Course& course, std::size_t num_items);
	
	/** Returns the radius of the symbol for a start, control or finish, in mm on the map. */
	static double symbolRadius(const CourseSetting& setting, CourseControl::Type type);
	
	/** Returns the bounding boxes of the controls' numbers which are displayed. */
	const std::vector<std::pair<QString, QRectF>>& labelRects() const { return label_rects; }
	
	/** The symbols for other elements of the overprint */
	static QStringList specialSymbols();
	
private:
	struct Label;
	
	void loadSymbols();
	void clear();
	void setSymbolScale(double scale);
	void add(Object* object);
	void addPoint(const QString& number, const MapCoordF& position, double rotation = 0);
	void addSpecial(const CourseSpecial& special);
	void addLine(const Symbol* symbol, const MapCoordF& from, const MapCoordF& to);
	void addText(const Symbol* symbol, const MapCoordF& center, const QString& text, double max_width = 0);
	void addLabels(const std::vector<Label>& labels, const CourseSetting& setting);
	void addCourse(const CourseSetting& setting, const Course& course, const std::vector<CourseItem>& items, std::size_t first, std::size_t last);
	void addDescription(const CourseSetting& setting, const Course& course, const QString& name, const std::vector<CourseItem>& items, std::size_t first, std::size_t last, unsigned int scale_denominator);
	
	std::unique_ptr<Map> layer_map;
	QHash<QString, const Symbol*> symbols;
	std::vector<Symbol*> scalable_symbols;
	LineSymbol* thin_line   = nullptr;  // owned by layer_map
	LineSymbol* thick_line  = nullptr;  // owned by layer_map
	AreaSymbol* background  = nullptr;  // owned by layer_map
	Symbol* small_text      = nullptr;  // owned by layer_map
	std::vector<LineSymbol*> route_lines;  // owned by layer_map
	std::vector<std::pair<QString, QRectF>> label_rects;
	double current_scale = 1.0;
	bool valid = false;
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_LAYER_H
