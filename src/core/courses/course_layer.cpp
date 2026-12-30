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

#include "course_layer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <utility>

#include <QtGlobal>
#include <QtMath>
#include <QColor>
#include <QCoreApplication>
#include <QLatin1Char>
#include <QLatin1String>
#include <QLineF>
#include <QLocale>
#include <QPointF>
#include <QStringList>

#include "core/map.h"
#include "core/map_color.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/objects/object.h"
#include "core/objects/text_object.h"
#include "core/renderables/renderable.h"
#include "core/symbols/area_symbol.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/symbol.h"
#include "core/symbols/text_symbol.h"


/// Q_INIT_RESOURCE must not be used in any namespace.
static void initResources()
{
	Q_INIT_RESOURCE(resources);
}


namespace OpenOrienteering {

namespace {

// Dimensions in the symbol set "Course Design", in mm
constexpr double control_radius = 3.175;   // outer radius
constexpr double finish_radius  = 3.675;   // outer radius
constexpr double start_radius   = 4.4;     // from the center to the corners

constexpr int num_boxes = 8;

double radius(CourseControl::Type type)
{
	switch (type)
	{
	case CourseControl::Start:
		return start_radius;
	case CourseControl::Control:
		return control_radius;
	case CourseControl::Finish:
		return finish_radius;
	}
	Q_UNREACHABLE();
}

/// The rows for event, classes (optional), and name of the course
int numTitleRows(const Course& course)
{
	return course.classes.isEmpty() ? 2 : 3;
}

/// Returns the overlap of a line and a rectangle, as length.
double overlap(const QLineF& line, const QRectF& rect)
{
	constexpr auto steps = 40;
	auto count = 0;
	for (int i = 0; i <= steps; ++i)
	{
		if (rect.contains(line.pointAt(qreal(i) / steps)))
			++count;
	}
	return line.length() * count / steps;
}

}  // namespace


struct CourseLayer::Label
{
	QString text;
	const CourseControl* control;
	std::vector<QLineF> legs;  // all legs of the course
};


CourseLayer::CourseLayer()
: layer_map(std::make_unique<Map>())
{
	loadSymbols();
}

CourseLayer::~CourseLayer() = default;


void CourseLayer::loadSymbols()
{
	// The symbol set is part of the program, because course setting doesn't work without it.
	initResources();
	if (!layer_map->loadFrom(QStringLiteral(":/courses/Course_Design_10000.omap")))
	{
		qWarning("Cannot load the symbol set for courses");
		return;
	}
	while (layer_map->getNumObjects() > 0)
		layer_map->deleteObject(layer_map->getCurrentPart()->getObject(0));
	
	auto const* black = static_cast<const MapColor*>(nullptr);
	auto const* white = static_cast<const MapColor*>(nullptr);
	for (int i = 0; i < layer_map->getNumColors(); ++i)
	{
		auto const* color = layer_map->getColor(i);
		if (color->getName() == QLatin1String("Black for control descriptions"))
			black = color;
		else if (color->getName() == QLatin1String("White below framing"))
			white = color;
	}
	
	for (int i = 0; i < layer_map->getNumSymbols(); ++i)
	{
		auto* symbol = layer_map->getSymbol(i);
		auto const number = symbol->getNumberAsString();
		if (!symbols.contains(number))
			symbols.insert(number, symbol);
		if (number.startsWith(QLatin1Char('7')) && number.length() >= 3)
			scalable_symbols.push_back(symbol);
	}
	
	for (auto const* number : { "701", "702", "703", "704", "706", "99.7", "99.8" })
	{
		if (!symbol(QLatin1String(number)))
			return;
	}
	if (!black || !white || symbol(QStringLiteral("99.7"))->getType() != Symbol::Text)
		return;
	
	auto const add_symbol = [this](Symbol* symbol) { layer_map->addSymbol(symbol, layer_map->getNumSymbols()); };
	thin_line = new LineSymbol();
	thin_line->setLineWidth(0.15);
	thin_line->setColor(black);
	thin_line->setCapStyle(LineSymbol::SquareCap);
	add_symbol(thin_line);
	thick_line = new LineSymbol();
	thick_line->setLineWidth(0.45);
	thick_line->setColor(black);
	thick_line->setCapStyle(LineSymbol::SquareCap);
	add_symbol(thick_line);
	background = new AreaSymbol();
	background->setColor(white);
	add_symbol(background);
	small_text = Symbol::duplicate(*symbol(QStringLiteral("99.7"))).release();
	small_text->scale(0.7);
	add_symbol(small_text);
	for (int i = 0; i < num_route_colors; ++i)
	{
		auto* color = new MapColor(QStringLiteral("Route %1").arg(i + 1), 0);
		color->setRgb(MapColorRgb(routeColor(i)));
		color->setCmykFromRgb();
		color->setOpacity(0.8f);
		layer_map->addColor(color, 0);
		auto* line = new LineSymbol();
		line->setLineWidth(0.6);
		line->setColor(color);
		line->setCapStyle(LineSymbol::RoundCap);
		line->setJoinStyle(LineSymbol::RoundJoin);
		add_symbol(line);
		route_lines.push_back(line);
	}
	valid = true;
}


void CourseLayer::setSymbolScale(double scale)
{
	if (!(scale > 0) || qFuzzyCompare(scale, current_scale))
		return;
	for (auto* symbol : scalable_symbols)
		symbol->scale(scale / current_scale);
	current_scale = scale;
}


std::vector<const Symbol*> CourseLayer::descriptionSymbols(int column) const
{
	std::vector<const Symbol*> result;
	auto const prefix = QString(QLatin1Char('|') + QString(QLatin1Char(char('C' + column))) + QLatin1Char('|'));
	for (int i = 0; i < layer_map->getNumSymbols(); ++i)
	{
		auto const* symbol = layer_map->getSymbol(i);
		// The text symbols are for dimensions, which are entered as text.
		// The symbol set wrongly assigns 12.x (other information) to column G.
		auto const is_other_information = symbol->getNumberAsString().startsWith(QLatin1String("12."));
		auto const matches = is_other_information ? (column == 5) : symbol->getName().startsWith(prefix);
		if (symbol->getType() == Symbol::Point && matches)
			result.push_back(symbol);
	}
	return result;
}


// static
QColor CourseLayer::routeColor(int rank)
{
	switch (rank)
	{
	case 0:
		return { 220, 30, 30 };
	case 1:
		return { 20, 90, 220 };
	default:
		return { 0, 130, 110 };
	}
}


// static
double CourseLayer::controlRadius(const CourseSetting& setting)
{
	return control_radius * setting.symbol_scale;
}


// static
QRectF CourseLayer::descriptionRect(const MapCoordF& top_left, const Course& course, std::size_t num_items)
{
	auto const num_rows = numTitleRows(course) + int(num_items);
	return { top_left, QSizeF(num_boxes * box_size, num_rows * box_size) };
}


// static
double CourseLayer::symbolRadius(const CourseSetting& setting, CourseControl::Type type)
{
	return radius(type) * setting.symbol_scale;
}


// static
QStringList CourseLayer::specialSymbols()
{
	return { QStringLiteral("708"), QStringLiteral("707"), QStringLiteral("709"), QStringLiteral("710"),
	         QStringLiteral("705"), QStringLiteral("711"), QStringLiteral("712"), QStringLiteral("713") };
}


void CourseLayer::add(Object* object)
{
	layer_map->addObject(object);
}

void CourseLayer::addPoint(const QString& number, const MapCoordF& position, double rotation)
{
	auto const* symbol = this->symbol(number);
	if (!symbol || symbol->getType() != Symbol::Point)
		return;
	auto* object = new PointObject(symbol);
	object->setPosition(position);
	if (symbol->isRotatable())
		object->setRotation(rotation);
	add(object);
}

void CourseLayer::addSpecial(const CourseSpecial& special)
{
	auto const* symbol = this->symbol(special.symbol);
	if (!symbol || special.coords.empty())
		return;
	switch (symbol->getType())
	{
	case Symbol::Point:
		addPoint(special.symbol, MapCoordF(special.coords.front()));
		break;
	case Symbol::Line:
		if (special.coords.size() > 1)
			add(new PathObject(symbol, MapCoordVector(begin(special.coords), end(special.coords))));
		break;
	case Symbol::Area:
		if (special.coords.size() > 2)
		{
			MapCoordVector coords(begin(special.coords), end(special.coords));
			coords.push_back(coords.front());
			coords.back().setClosePoint(true);
			coords.back().setHolePoint(true);
			add(new PathObject(symbol, coords));
			// The outline makes the area visible at any size.
			if (auto const* outline = this->symbol(special.symbol + QLatin1String(".1")))
				add(new PathObject(outline, coords));
		}
		break;
	default:
		break;
	}
}

void CourseLayer::addLine(const Symbol* symbol, const MapCoordF& from, const MapCoordF& to)
{
	add(new PathObject(symbol, MapCoordVector { MapCoord(from), MapCoord(to) }));
}

void CourseLayer::addText(const Symbol* symbol, const MapCoordF& center, const QString& text, double max_width)
{
	auto object = std::make_unique<TextObject>(symbol);
	object->setAnchorPosition(center);
	object->setHorizontalAlignment(TextObject::AlignHCenter);
	object->setVerticalAlignment(TextObject::AlignVCenter);
	object->setText(text);
	if (max_width > 0)
	{
		object->update();
		if (object->getExtent().width() > max_width && symbol != small_text)
		{
			object->setSymbol(small_text, true);
			object->update();
		}
		auto shortened = text;
		while (shortened.length() > 1 && object->getExtent().width() > max_width)
		{
			shortened.chop(1);
			object->setText(shortened + QChar(0x2026));
			object->update();
		}
	}
	add(object.release());
}


void CourseLayer::addLabels(const std::vector<Label>& labels, const CourseSetting& setting)
{
	std::vector<QRectF> occupied;
	for (auto const& control : setting.controls)
	{
		auto const r = radius(control.type) * setting.symbol_scale;
		for (auto const& label : labels)
		{
			if (label.control == &control)
			{
				occupied.emplace_back(MapCoordF(control.position) - MapCoordF(r, r), QSizeF(2 * r, 2 * r));
				break;
			}
		}
	}
	
	for (auto const& label : labels)
	{
		auto object = std::make_unique<TextObject>(symbol(QStringLiteral("703")));
		object->setHorizontalAlignment(TextObject::AlignHCenter);
		object->setVerticalAlignment(TextObject::AlignVCenter);
		object->setText(label.text);
		object->setAnchorPosition(MapCoordF(0, 0));
		object->update();
		auto const size = object->getExtent().size();
		
		if (label.control->has_label_offset)
		{
			object->setAnchorPosition(MapCoordF(label.control->position) + MapCoordF(label.control->label_offset));
			object->update();
			occupied.push_back(object->getExtent());
			label_rects.emplace_back(label.control->code, object->getExtent());
			add(object.release());
			continue;
		}
		
		// Find the position with the least overlap with legs and other elements
		auto const center = MapCoordF(label.control->position);
		auto const r = radius(label.control->type) * setting.symbol_scale;
		auto best = center;
		auto best_rect = QRectF{};
		auto best_penalty = std::numeric_limits<double>::max();
		constexpr auto steps = 16;
		for (int i = 0; i < steps; ++i)
		{
			// The upper right is preferred.
			auto const angle = -M_PI / 4 + 2 * M_PI * i / steps;
			auto const direction = MapCoordF(std::cos(angle), std::sin(angle));
			auto const distance = r + 0.3 + 0.5 * (std::abs(direction.x()) * size.width() + std::abs(direction.y()) * size.height());
			auto const position = center + direction * distance;
			auto const rect = QRectF(position - MapCoordF(0.5 * size.width(), 0.5 * size.height()), size);
			auto penalty = 0.01 * std::min(i, steps - i);
			for (auto const& leg : label.legs)
				penalty += overlap(leg, rect);
			for (auto const& other : occupied)
			{
				auto const common = other.intersected(rect);
				// The own circle's rectangle has got free corners.
				if (!common.isEmpty() && other.center() != QPointF(center))
					penalty += std::sqrt(common.width() * common.height());
			}
			if (penalty < best_penalty)
			{
				best = position;
				best_rect = rect;
				best_penalty = penalty;
			}
		}
		object->setAnchorPosition(best);
		occupied.push_back(best_rect);
		label_rects.emplace_back(label.control->code, best_rect);
		add(object.release());
	}
}


void CourseLayer::addCourse(const CourseSetting& setting, const Course& course, const std::vector<CourseItem>& items, std::size_t first, std::size_t last)
{
	auto const scale = setting.symbol_scale;
	
	// The controls in this part of the course, and their labels
	struct Stop { const CourseControl* control; CourseControl::Type type; };
	std::vector<Stop> stops;
	std::vector<std::pair<const CourseControl*, QStringList>> numbers;
	auto number = course.first_number - 1;
	for (std::size_t i = 0; i < items.size(); ++i)
	{
		auto const* control = setting.findControl(items[i].code);
		if (!control)
			continue;
		if (control->type == CourseControl::Control)
			++number;
		if (i < first || i > last)
			continue;
		// After a map exchange, the course starts with a triangle.
		auto const type = (i == first && first > 0) ? CourseControl::Start : control->type;
		stops.push_back({control, type});
		if (type != CourseControl::Control)
			continue;
		auto label = std::find_if(begin(numbers), end(numbers), [control](auto const& item) { return item.first == control; });
		if (label == end(numbers))
			label = numbers.insert(label, {control, {}});
		if (!course.score)
			label->second.push_back(QString::number(number));
	}
	
	std::vector<QLineF> legs;
	for (std::size_t i = 0; i < stops.size(); ++i)
	{
		auto const position = MapCoordF(stops[i].control->position);
		auto direction = MapCoordF(0, -1);
		if (i + 1 < stops.size())
		{
			auto points = setting.legPoints(stops[i].control->code, stops[i + 1].control->code);
			auto const first_distance = points[0].distanceTo(points[1]);
			if (first_distance > 0)
				direction = (points[1] - points[0]) / first_distance;
			// The line ends at the symbols.
			auto const from_radius = radius(stops[i].type) * scale;
			auto const to_radius = radius(stops[i + 1].type) * scale;
			auto const last_direction = points[points.size() - 2] - points.back();
			auto const last_distance = points[points.size() - 2].distanceTo(points.back());
			auto const has_space = points.size() == 2 ? (first_distance > from_radius + to_radius)
			                                          : (first_distance > from_radius && last_distance > to_radius);
			if (!course.score && has_space)
			{
				points.front() = points.front() + direction * from_radius;
				points.back() = points.back() + last_direction * (to_radius / last_distance);
				MapCoordVector coords;
				for (std::size_t k = 0; k < points.size(); ++k)
				{
					coords.emplace_back(points[k]);
					if (k > 0)
						legs.emplace_back(points[k - 1], points[k]);
				}
				add(new PathObject(symbol(QStringLiteral("704")), coords));
			}
		}
		switch (stops[i].type)
		{
		case CourseControl::Start:
			// The symbol's tip points to the top.
			addPoint(QStringLiteral("701"), position, std::atan2(-direction.y(), direction.x()) - M_PI / 2);
			break;
		case CourseControl::Control:
			addPoint(QStringLiteral("702"), position);
			break;
		case CourseControl::Finish:
			addPoint(QStringLiteral("706"), position);
			break;
		}
	}
	
	std::vector<Label> labels;
	for (auto const& item : numbers)
	{
		auto text = item.second.join(QLatin1Char('/'));
		if (course.score || course.label == Course::LabelCode)
			text = item.first->code;
		else if (course.label == Course::LabelNumberAndCode)
			text += QLatin1Char('-') + item.first->code;
		labels.push_back({text, item.first, legs});
	}
	addLabels(labels, setting);
}


void CourseLayer::addDescription(const CourseSetting& setting, const Course& course, const QString& name, const std::vector<CourseItem>& items, std::size_t first, std::size_t last, unsigned int scale_denominator)
{
	std::vector<CourseItem> part(begin(items) + std::ptrdiff_t(first), begin(items) + std::ptrdiff_t(last) + 1);
	part.erase(std::remove_if(begin(part), end(part), [&setting](const CourseItem& item) { return !setting.findControl(item.code); }), end(part));
	auto const origin = MapCoordF(course.description_position);
	auto const rect = descriptionRect(origin, course, part.size());
	auto const name_row = numTitleRows(course) - 1;
	auto const width = rect.width();
	auto const locale = QLocale();
	auto const box_center = [origin](int column, int row) {
		return origin + MapCoordF((column + 0.5) * box_size, (row + 0.5) * box_size);
	};
	
	MapCoordVector outline = { MapCoord(rect.topLeft()), MapCoord(rect.topRight()), MapCoord(rect.bottomRight()), MapCoord(rect.bottomLeft()), MapCoord(rect.topLeft()) };
	outline.back().setClosePoint(true);
	outline.back().setHolePoint(true);
	add(new PathObject(background, outline));
	add(new PathObject(thick_line, outline));
	
	// Title rows: event; course, length, climb
	auto const horizontal = [&](int row, const Symbol* line) {
		auto const y = MapCoordF(0, row * box_size);
		addLine(line, origin + y, origin + y + MapCoordF(width, 0));
	};
	auto const vertical = [&](int column, int first_row, int last_row, const Symbol* line) {
		auto const x = MapCoordF(column * box_size, 0);
		addLine(line, origin + x + MapCoordF(0, first_row * box_size), origin + x + MapCoordF(0, last_row * box_size));
	};
	addText(small_text, origin + MapCoordF(0.5 * width, 0.5 * box_size), setting.event_name.isEmpty() ? name : setting.event_name, width - 2);
	horizontal(1, thin_line);
	if (name_row > 1)
	{
		addText(small_text, origin + MapCoordF(0.5 * width, 1.5 * box_size), course.classes, width - 2);
		horizontal(2, thin_line);
	}
	addText(small_text, origin + MapCoordF(1.5 * box_size, (name_row + 0.5) * box_size), name, 3 * box_size - 1);
	auto const length = 0.001 * setting.length(items, scale_denominator);
	if (!course.score)
		addText(small_text, origin + MapCoordF(4.5 * box_size, (name_row + 0.5) * box_size), locale.toString(length, 'f', 1) + QLatin1String(" km"));
	if (course.climb > 0)
		addText(small_text, origin + MapCoordF(7 * box_size, (name_row + 0.5) * box_size), locale.toString(course.climb) + QLatin1String(" m"));
	vertical(3, name_row, name_row + 1, thick_line);
	vertical(6, name_row, name_row + 1, thick_line);
	horizontal(name_row + 1, thick_line);
	
	auto number = course.first_number - 1;
	for (std::size_t i = 0; i < first; ++i)
	{
		auto const* control = setting.findControl(items[i].code);
		if (control && control->type == CourseControl::Control)
			++number;
	}
	auto row = name_row + 1;
	auto rows_in_group = 0;
	for (std::size_t i = 0; i < part.size(); ++i, ++row)
	{
		auto const* control = setting.findControl(part[i].code);
		auto const is_last = i + 1 == part.size();
		auto const is_continuation = i == 0 && first > 0;
		auto const distance_to_last = [&]() {
			if (i == 0)
				return 0.0;
			return setting.length({ part[i - 1], part[i] }, scale_denominator);
		};
		
		if (control->type == CourseControl::Finish)
		{
			// The type of route is given in column C.
			auto route = control->description[0];
			if (!route.startsWith(QLatin1String("14.")) || !symbol(route))
				route = QStringLiteral("14.3");
			addPoint(route, origin + MapCoordF(0.5 * width, (row + 0.5) * box_size));
			auto const distance = course.score ? 0.0 : distance_to_last();
			if (distance > 0)
				addText(small_text, origin + MapCoordF(0.5 * width, (row + 0.5) * box_size), QString::number(qRound(distance / 10) * 10) + QLatin1String(" m"));
		}
		else
		{
			if (control->type == CourseControl::Start || is_continuation)
			{
				addPoint(QStringLiteral("99.6"), box_center(0, row));
			}
			else
			{
				++number;
				if (!course.score)
					addText(symbol(QStringLiteral("99.7")), box_center(0, row), QString::number(number), box_size - 0.5);
			}
			if (control->type == CourseControl::Control)
				addText(symbol(QStringLiteral("99.8")), box_center(1, row), control->code, box_size - 0.5);
			for (int column = 0; column < CourseControl::num_columns; ++column)
			{
				auto const& text = control->description[std::size_t(column)];
				if (text.isEmpty())
					continue;
				auto const* description_symbol = symbol(text);
				if (description_symbol && description_symbol->getType() == Symbol::Point && !text.startsWith(QLatin1String("14.")))
					addPoint(text, box_center(column + 2, row));
				else
					addText(small_text, box_center(column + 2, row), text, box_size - 0.5);
			}
			for (int column = 1; column < num_boxes; ++column)
				vertical(column, row, row + 1, (column == 3 || column == 6) ? thick_line : thin_line);
		}
		
		if (!is_last)
		{
			++rows_in_group;
			auto const next_is_finish = setting.findControl(part[i + 1].code)->type == CourseControl::Finish;
			auto const is_thick = control->type == CourseControl::Start || is_continuation || next_is_finish || rows_in_group == 3;
			horizontal(row + 1, is_thick ? thick_line : thin_line);
			if (is_thick)
				rows_in_group = 0;
		}
	}
}


void CourseLayer::clear()
{
	auto* part = layer_map->getCurrentPart();
	while (part->getNumObjects() > 0)
		part->deleteObject(part->getNumObjects() - 1);
	label_rects.clear();
}


QRectF CourseLayer::showDescription(const CourseSetting& setting, int index, int variation, unsigned int scale_denominator)
{
	clear();
	if (!valid)
		return {};
	
	Course course;
	if (index >= 0 && std::size_t(index) < setting.courses.size())
	{
		course = setting.courses[std::size_t(index)];
	}
	else
	{
		course.name = QCoreApplication::translate("OpenOrienteering::CourseWidget", "All controls");
		course.score = true;
		auto controls = setting.controls;
		controls.erase(std::remove_if(begin(controls), end(controls), [](const CourseControl& control) { return control.type == CourseControl::Finish; }), end(controls));
		std::stable_sort(begin(controls), end(controls), [](const CourseControl& a, const CourseControl& b) {
			return a.type != b.type ? a.type < b.type : a.code.toInt() < b.code.toInt();
		});
		for (auto const& control : controls)
			course.sequence += control.code + QLatin1Char(' ');
	}
	course.description_position = MapCoord(0, 0);
	
	auto const sequence = CourseSequence::parse(course.sequence);
	if (sequence.empty())
		return {};
	variation = qBound(0, variation, sequence.numVariations() - 1);
	auto const items = sequence.items(variation);
	auto const num_items = std::count_if(begin(items), end(items), [&setting](const CourseItem& item) { return setting.findControl(item.code); });
	if (num_items == 0)
		return {};
	auto name = course.name;
	auto const variation_name = sequence.variationName(variation);
	if (!variation_name.isEmpty())
		name += QLatin1Char(' ') + variation_name;
	addDescription(setting, course, name, items, 0, items.size() - 1, scale_denominator);
	return descriptionRect({}, course, std::size_t(num_items));
}


void CourseLayer::update(const CourseSetting& setting, const CourseView& view, unsigned int scale_denominator)
{
	clear();
	if (!valid || !view.visible)
		return;
	
	// The fastest routes are drawn last, i.e. on top of the others.
	for (int rank = num_route_colors - 1; rank >= 0; --rank)
	{
		for (auto const& route : view.routes)
		{
			if (std::min(route.rank, num_route_colors - 1) == rank && route.coords.size() > 1)
				add(new PathObject(route_lines[std::size_t(rank)], route.coords));
		}
	}
	
	setSymbolScale(setting.symbol_scale);
	for (auto const& special : setting.specials)
	{
		if (setting.isVisible(special, view.course))
			addSpecial(special);
	}
	if (view.course < 0 || std::size_t(view.course) >= setting.courses.size())
	{
		// All controls
		std::vector<Label> labels;
		for (auto const& control : setting.controls)
		{
			auto const number = control.type == CourseControl::Start ? "701" : (control.type == CourseControl::Finish ? "706" : "702");
			addPoint(QLatin1String(number), MapCoordF(control.position));
			labels.push_back({control.code, &control, {}});
		}
		addLabels(labels, setting);
		return;
	}
	
	auto const& course = setting.courses[std::size_t(view.course)];
	auto const sequence = CourseSequence::parse(course.sequence);
	if (sequence.empty())
		return;
	auto const variation = qBound(0, view.variation, sequence.numVariations() - 1);
	auto const items = sequence.items(variation);
	auto const parts = CourseSetting::mapParts(items);
	auto first = std::size_t(0);
	auto last = items.empty() ? 0 : items.size() - 1;
	if (view.part >= 0 && std::size_t(view.part) + 1 < parts.size())
	{
		first = parts[std::size_t(view.part)];
		last = parts[std::size_t(view.part) + 1];
	}
	if (items.empty())
		return;
	addCourse(setting, course, items, first, last);
	
	if (view.show_description && course.has_description_position)
	{
		auto name = course.name;
		auto const variation_name = sequence.variationName(variation);
		if (!variation_name.isEmpty())
			name += QLatin1Char(' ') + variation_name;
		addDescription(setting, course, name, items, first, last, scale_denominator);
	}
}


void CourseLayer::draw(QPainter* painter, const RenderConfig& config)
{
	if (layer_map->getNumObjects() == 0)
		return;
	RenderConfig layer_config = { *layer_map, config.bounding_box, config.scaling, config.options, config.opacity };
	layer_map->draw(painter, layer_config);
}


}  // namespace OpenOrienteering
