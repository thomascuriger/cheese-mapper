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

#include "course_tool.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

#include <Qt>
#include <QtGlobal>
#include <QColor>
#include <QCursor>
#include <QFont>
#include <QKeyEvent>
#include <QLatin1String>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>

#include "core/courses/course_layer.h"
#include "core/map.h"
#include "core/map_view.h"
#include "core/symbols/symbol.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_widget.h"
#include "util/util.h"


namespace OpenOrienteering {

namespace {

double distanceToSegment(const MapCoordF& position, const MapCoordF& from, const MapCoordF& to)
{
	auto const direction = to - from;
	auto const length_squared = direction.lengthSquared();
	if (length_squared <= 0)
		return position.distanceTo(from);
	auto const offset = position - from;
	auto const t = qBound(0.0, (offset.x() * direction.x() + offset.y() * direction.y()) / length_squared, 1.0);
	return position.distanceTo(from + direction * t);
}

QCursor cursorFor(CourseTool::Mode mode)
{
	if (mode == CourseTool::Select)
		return QCursor(Qt::ArrowCursor);
	return QCursor(QPixmap(QString::fromLatin1(":/images/cursor-crosshair.png")), 11, 11);
}

}  // namespace


CourseTool::CourseTool(MapEditorController* editor, QAction* tool_action, Mode mode, const QString& symbol)
: MapEditorToolBase(cursorFor(mode), Other, editor, tool_action)
, mode(mode)
, symbol(symbol)
{}

CourseTool::~CourseTool() = default;


void CourseTool::initImpl()
{
	connect(map(), &Map::courseSettingChanged, this, &CourseTool::courseChanged);
}


void CourseTool::courseChanged()
{
	// While dragging, e.g. undo may remove the moved element.
	dragged = {};
	drag_places_element = false;
	updateDirtyRect();
	updateStatusText();
}


const Course* CourseTool::course() const
{
	auto const index = map()->courseView().course;
	auto const& courses = map()->courseSetting().courses;
	return (index >= 0 && std::size_t(index) < courses.size()) ? &courses[std::size_t(index)] : nullptr;
}


std::vector<CourseItem> CourseTool::items() const
{
	auto const* course = this->course();
	if (!course)
		return {};
	auto const sequence = CourseSequence::parse(course->sequence);
	return sequence.items(qBound(0, map()->courseView().variation, sequence.numVariations() - 1));
}


std::pair<int, int> CourseTool::visibleRange(const std::vector<CourseItem>& items) const
{
	auto const part = map()->courseView().part;
	auto const parts = CourseSetting::mapParts(items);
	if (part >= 0 && std::size_t(part) + 1 < parts.size())
		return { int(parts[std::size_t(part)]), int(parts[std::size_t(part) + 1]) };
	return { 0, int(items.size()) - 1 };
}


bool CourseTool::isVisible(const std::vector<CourseItem>& items, const QString& code) const
{
	auto const range = visibleRange(items);
	for (int i = range.first; i <= range.second; ++i)
	{
		if (items[std::size_t(i)].code == code)
			return true;
	}
	return false;
}


double CourseTool::tolerance() const
{
	return 0.001 * mapWidget()->getMapView()->pixelToLength(clickTolerance());
}


CourseTool::Hit CourseTool::hitTest(const MapCoordF& position) const
{
	auto const& setting = map()->courseSetting();
	auto const& view = map()->courseView();
	auto const items = this->items();
	auto const* course = this->course();
	Hit hit;
	if (mode == PlaceDescription || mode == PlaceSpecial || !view.visible)
		return hit;
	
	// Controls. While placing controls, all of them are available.
	auto best_distance = std::numeric_limits<double>::max();
	for (auto const& control : setting.controls)
	{
		if (mode == Select && course && !isVisible(items, control.code))
			continue;
		auto const distance = MapCoordF(control.position).distanceTo(position);
		if (distance < best_distance && distance <= qMax(CourseLayer::symbolRadius(setting, control.type), tolerance()))
		{
			best_distance = distance;
			hit.type = Hit::Control;
			hit.code = control.code;
		}
	}
	if (hit.type != Hit::Nothing || mode != Select)
		return hit;
	
	for (auto const& label : map()->courseLayer().labelRects())
	{
		if (label.second.contains(position))
		{
			hit.type = Hit::Label;
			hit.code = label.first;
			return hit;
		}
	}
	
	if (course && !course->score)
	{
		best_distance = tolerance();
		auto const range = visibleRange(items);
		for (auto i = std::size_t(range.first) + 1; int(i) <= range.second; ++i)
		{
			auto const points = setting.legPoints(items[i - 1].code, items[i].code);
			for (std::size_t k = 1; k < points.size(); ++k)
			{
				auto const distance = distanceToSegment(position, points[k - 1], points[k]);
				if (distance > best_distance)
					continue;
				best_distance = distance;
				hit.type = Hit::Leg;
				hit.index = int(i) - 1;
				hit.segment = int(k) - 1;
				hit.bend = -1;
				if (k > 1 && position.distanceTo(points[k - 1]) <= tolerance())
					hit.bend = int(k) - 2;
				else if (k + 1 < points.size() && position.distanceTo(points[k]) <= tolerance())
					hit.bend = int(k) - 1;
			}
		}
		if (hit.type != Hit::Nothing)
			return hit;
	}
	
	if (course && view.show_description && course->has_description_position
	    && CourseLayer::descriptionRect(MapCoordF(course->description_position), *course, items.size()).contains(position))
	{
		hit.type = Hit::Description;
		return hit;
	}
	
	for (std::size_t i = 0; i < setting.specials.size(); ++i)
	{
		auto const& special = setting.specials[i];
		if (!setting.isVisible(special, view.course))
			continue;
		auto found = false;
		if (special.coords.size() == 1)
		{
			found = position.distanceTo(MapCoordF(special.coords.front())) <= qMax(2.0 * setting.symbol_scale, tolerance());
		}
		else
		{
			QPolygonF polygon;
			for (std::size_t k = 0; k < special.coords.size(); ++k)
			{
				polygon.push_back(MapCoordF(special.coords[k]));
				if (k > 0)
					found |= distanceToSegment(position, MapCoordF(special.coords[k - 1]), MapCoordF(special.coords[k])) <= tolerance();
			}
			auto const* symbol = map()->courseLayer().symbol(special.symbol);
			if (symbol && symbol->getType() == Symbol::Area)
				found |= polygon.containsPoint(position, Qt::OddEvenFill);
		}
		if (found)
		{
			hit.type = Hit::Special;
			hit.index = int(i);
		}
	}
	return hit;
}


void CourseTool::selectAt(const MapCoordF& position)
{
	auto view = map()->courseView();
	auto const hit = hitTest(position);
	auto const items = this->items();
	auto const previous = view.selection == CourseView::ItemSelected ? view.selected : -1;
	view.select(CourseView::NoSelection, -1);
	switch (hit.type)
	{
	case Hit::Control:
	case Hit::Label:
		if (course())
		{
			// If the control is visited several times, clicking again selects the next visit.
			auto const range = visibleRange(items);
			auto const count = range.second - range.first + 1;
			auto const start = (previous >= range.first && previous <= range.second) ? previous - range.first : -1;
			for (int i = 1; i <= count; ++i)
			{
				auto const index = range.first + (start + i) % count;
				if (items[std::size_t(index)].code == hit.code)
				{
					view.select(CourseView::ItemSelected, index);
					break;
				}
			}
		}
		else
		{
			auto const& controls = map()->courseSetting().controls;
			auto const it = std::find_if(begin(controls), end(controls), [&hit](const CourseControl& control) { return control.code == hit.code; });
			view.select(CourseView::ControlSelected, int(it - begin(controls)));
		}
		break;
	case Hit::Leg:
		view.select(CourseView::LegSelected, hit.index);
		break;
	case Hit::Special:
		view.select(CourseView::SpecialSelected, hit.index);
		break;
	case Hit::Description:
	case Hit::Nothing:
		break;
	}
	map()->setCourseView(view);
}


void CourseTool::placeControl(const QString& code, CourseSetting setting)
{
	auto view = map()->courseView();
	auto const* control = setting.findControl(code);
	if (!course())
	{
		view.select(CourseView::ControlSelected, int(control - setting.controls.data()));
		map()->changeCourseSetting(setting);
		map()->setCourseView(view);
		return;
	}
	
	auto const course_index = std::size_t(view.course);
	auto position = -1;
	auto const& old_sequence = setting.courses[course_index].sequence;
	if (control->type == CourseControl::Control && !old_sequence.isEmpty() && CourseSequence::parse(old_sequence).empty())
	{
		// The sequence is being edited, and has got errors.
		setting.appendToCourse(course_index, code);
	}
	else if (control->type != CourseControl::Control)
	{
		setting.appendToCourse(course_index, code);
		// The first start and finish are used by all courses.
		auto const type = control->type;
		if (std::count_if(begin(setting.controls), end(setting.controls), [type](const CourseControl& other) { return other.type == type; }) == 1)
		{
			for (std::size_t i = 0; i < setting.courses.size(); ++i)
			{
				if (!CourseSequence::parse(setting.courses[i].sequence).codes().contains(code))
					setting.appendToCourse(i, code);
			}
		}
	}
	else
	{
		auto const items = this->items();
		auto index = -1;
		if ((view.selection == CourseView::ItemSelected || view.selection == CourseView::LegSelected)
		    && view.selected >= 0 && view.selected < int(items.size()))
			index = view.selected;
		else
		{
			auto const range = visibleRange(items);
			index = setting.bestInsertion(items, MapCoordF(control->position), range.first, range.second);
		}
		// Nothing can follow the finish.
		auto const* previous = index >= 0 ? setting.findControl(items[std::size_t(index)].code) : nullptr;
		if (previous && previous->type == CourseControl::Finish)
			previous = --index >= 0 ? setting.findControl(items[std::size_t(index)].code) : nullptr;
		if (previous && previous->code == code)
			return;  // Avoid the same control twice in succession, e.g. by a double click
		position = index >= 0 ? items[std::size_t(index)].position : -1;
		setting.insertIntoCourse(course_index, position, code);
	}
	
	// The new control becomes selected. So the next one will follow it.
	auto const sequence = CourseSequence::parse(setting.courses[course_index].sequence);
	auto const new_items = sequence.items(qBound(0, view.variation, sequence.numVariations() - 1));
	view.select(CourseView::NoSelection, -1);
	for (std::size_t i = 0; i < new_items.size(); ++i)
	{
		if (new_items[i].code == code && (control->type != CourseControl::Control || new_items[i].position == position + 1))
			view.select(CourseView::ItemSelected, int(i));
	}
	if (control->type == CourseControl::Finish)
		view.select(CourseView::NoSelection, -1);
	map()->changeCourseSetting(setting);
	map()->setCourseView(view);
}


void CourseTool::place()
{
	auto setting = map()->courseSetting();
	auto code = hitTest(cur_pos_map).code;
	if (code.isEmpty())
	{
		CourseControl control;
		control.type = mode == PlaceStart ? CourseControl::Start : (mode == PlaceFinish ? CourseControl::Finish : CourseControl::Control);
		control.code = setting.nextCode(control.type);
		control.position = MapCoord(cur_pos_map);
		code = control.code;
		setting.controls.push_back(control);
	}
	else if (!course())
	{
		return;  // The control exists already.
	}
	placeControl(code, setting);
}


void CourseTool::clickRelease()
{
	switch (mode)
	{
	case Select:
		selectAt(cur_pos_map);
		break;
	case PlaceStart:
	case PlaceControl:
	case PlaceFinish:
		place();
		if (mode != PlaceControl)
			emit placed(mode);
		break;
	case PlaceDescription:
		if (course())
		{
			auto setting = map()->courseSetting();
			auto& course = setting.courses[std::size_t(map()->courseView().course)];
			course.has_description_position = true;
			course.description_position = MapCoord(cur_pos_map);
			map()->changeCourseSetting(setting);
			emit placed(mode);
		}
		break;
	case PlaceSpecial:
		{
			auto const* special_symbol = map()->courseLayer().symbol(symbol);
			if (!special_symbol)
				return;
			new_coords.push_back(MapCoord(cur_pos_map));
			if (special_symbol->getType() == Symbol::Point)
				finishSpecial();
			updateDirtyRect();
			updateStatusText();
		}
		break;
	}
}


void CourseTool::finishSpecial()
{
	// A double click adds the last point twice.
	while (new_coords.size() > 1 && MapCoordF(new_coords.back()).distanceTo(MapCoordF(new_coords[new_coords.size() - 2])) < 0.1)
		new_coords.pop_back();
	auto const* special_symbol = map()->courseLayer().symbol(symbol);
	auto const min_size = !special_symbol || special_symbol->getType() == Symbol::Point ? 1u : (special_symbol->getType() == Symbol::Area ? 3u : 2u);
	if (new_coords.size() < min_size)
		return;
	auto setting = map()->courseSetting();
	CourseSpecial special;
	special.symbol = symbol;
	special.coords = new_coords;
	if (auto const* course = this->course())
		special.course = course->name;
	setting.specials.push_back(special);
	new_coords.clear();
	map()->changeCourseSetting(setting);
}


bool CourseTool::mousePressEvent(QMouseEvent* event, const MapCoordF& map_coord, MapWidget* widget)
{
	if (!new_coords.empty() && event->button() == Qt::RightButton)
	{
		finishSpecial();
		updateDirtyRect();
		updateStatusText();
		return true;
	}
	return MapEditorToolBase::mousePressEvent(event, map_coord, widget);
}


bool CourseTool::mouseDoubleClickEvent(QMouseEvent* event, const MapCoordF& map_coord, MapWidget* widget)
{
	if (new_coords.empty())
		return MapEditorToolBase::mouseDoubleClickEvent(event, map_coord, widget);
	finishSpecial();
	updateDirtyRect();
	updateStatusText();
	return true;
}


void CourseTool::mouseMove()
{
	if (!new_coords.empty())
		updateDirtyRect();
}


void CourseTool::dragStart()
{
	auto const& setting = map()->courseSetting();
	dragged = {};
	drag_offset = MapCoordF();
	drag_places_element = mode != Select;
	auto const hit = hitTest(click_pos_map);
	auto const* control = setting.findControl(hit.code);
	switch (hit.type)
	{
	case Hit::Control:
		drag_offset = MapCoordF(control->position) - click_pos_map;
		break;
	case Hit::Label:
		for (auto const& label : map()->courseLayer().labelRects())
		{
			if (label.first == hit.code)
				drag_offset = MapCoordF(label.second.center()) - click_pos_map;
		}
		break;
	case Hit::Description:
		drag_offset = MapCoordF(course()->description_position) - click_pos_map;
		break;
	case Hit::Leg:
	case Hit::Special:
		drag_offset = MapCoordF();
		break;
	case Hit::Nothing:
		return;
	}
	drag_places_element = false;
	dragged = hit;
}


void CourseTool::dragMove()
{
	updateDirtyRect();
}


std::vector<MapCoordF> CourseTool::draggedLine() const
{
	auto const& setting = map()->courseSetting();
	std::vector<MapCoordF> points;
	if (dragged.type == Hit::Leg)
	{
		auto const items = this->items();
		points = setting.legPoints(items[std::size_t(dragged.index)].code, items[std::size_t(dragged.index) + 1].code);
		if (dragged.bend >= 0)
			points[std::size_t(dragged.bend) + 1] = cur_pos_map;
		else
			points.insert(begin(points) + dragged.segment + 1, cur_pos_map);
	}
	else if (dragged.type == Hit::Special)
	{
		for (auto const& coord : setting.specials[std::size_t(dragged.index)].coords)
			points.push_back(MapCoordF(coord) + cur_pos_map - click_pos_map);
	}
	return points;
}


void CourseTool::dragFinish()
{
	if (drag_places_element)
	{
		drag_places_element = false;
		clickRelease();
		return;
	}
	
	auto setting = map()->courseSetting();
	auto const position = cur_pos_map + drag_offset;
	auto* control = setting.findControl(dragged.code);
	auto const type = dragged.type;
	switch (type)
	{
	case Hit::Control:
		control->position = MapCoord(position);
		break;
	case Hit::Label:
		// The default position is restored by dropping the number on the control.
		control->has_label_offset = position.distanceTo(MapCoordF(control->position)) > CourseLayer::symbolRadius(setting, control->type);
		control->label_offset = MapCoord(position - MapCoordF(control->position));
		break;
	case Hit::Description:
		setting.courses[std::size_t(map()->courseView().course)].description_position = MapCoord(position);
		break;
	case Hit::Leg:
		{
			auto const items = this->items();
			auto points = draggedLine();
			// The bend is removed when the line is straight again.
			auto const index = std::size_t(dragged.bend >= 0 ? dragged.bend : dragged.segment) + 1;
			if (distanceToSegment(points[index], points[index - 1], points[index + 1]) < tolerance())
				points.erase(begin(points) + std::ptrdiff_t(index));
			std::vector<MapCoord> bends;
			for (std::size_t i = 1; i + 1 < points.size(); ++i)
				bends.push_back(MapCoord(points[i]));
			setting.setBends(items[std::size_t(dragged.index)].code, items[std::size_t(dragged.index) + 1].code, bends);
		}
		break;
	case Hit::Special:
		{
			auto const points = draggedLine();
			std::transform(begin(points), end(points), begin(setting.specials[std::size_t(dragged.index)].coords),
			               [](const MapCoordF& point) { return MapCoord(point); });
		}
		break;
	case Hit::Nothing:
		break;
	}
	dragCanceled();
	if (type != Hit::Nothing)
		map()->changeCourseSetting(setting);
}


void CourseTool::dragCanceled()
{
	drag_places_element = false;
	dragged = {};
	updateDirtyRect();
}


// static
bool CourseTool::deleteSelected(Map& map)
{
	auto setting = map.courseSetting();
	auto view = map.courseView();
	auto const index = std::size_t(view.selected);
	auto const has_course = view.course >= 0 && std::size_t(view.course) < setting.courses.size();
	std::vector<CourseItem> items;
	if (has_course)
	{
		auto const sequence = CourseSequence::parse(setting.courses[std::size_t(view.course)].sequence);
		items = sequence.items(qBound(0, view.variation, sequence.numVariations() - 1));
	}
	switch (view.selected < 0 ? CourseView::NoSelection : view.selection)
	{
	case CourseView::ItemSelected:
		if (index >= items.size())
			return false;
		setting.removeFromCourse(std::size_t(view.course), items[index].position);
		// Select the previous control, in order to continue there
		view.select(index > 0 ? CourseView::ItemSelected : CourseView::NoSelection, view.selected - 1);
		break;
	case CourseView::LegSelected:
		if (index + 1 >= items.size() || setting.legPoints(items[index].code, items[index + 1].code).size() <= 2)
			return false;
		setting.setBends(items[index].code, items[index + 1].code, {});
		break;
	case CourseView::ControlSelected:
		if (index >= setting.controls.size())
			return false;
		setting.removeControl(QString(setting.controls[index].code));
		view.select(CourseView::NoSelection, -1);
		break;
	case CourseView::SpecialSelected:
		if (index >= setting.specials.size())
			return false;
		setting.specials.erase(begin(setting.specials) + view.selected);
		view.select(CourseView::NoSelection, -1);
		break;
	case CourseView::NoSelection:
		return false;
	}
	map.changeCourseSetting(setting);
	map.setCourseView(view);
	return true;
}


bool CourseTool::keyPress(QKeyEvent* event)
{
	switch (event->key())
	{
	case Qt::Key_Delete:
	case Qt::Key_Backspace:
		if (!new_coords.empty())
		{
			new_coords.pop_back();
			updateDirtyRect();
			return true;
		}
		return deleteSelected(*map());
	case Qt::Key_Return:
	case Qt::Key_Enter:
		if (new_coords.empty())
			return false;
		finishSpecial();
		updateDirtyRect();
		return true;
	case Qt::Key_Escape:
		if (!new_coords.empty())
		{
			new_coords.clear();
			updateDirtyRect();
			return true;
		}
		if (map()->courseView().selection != CourseView::NoSelection)
		{
			auto view = map()->courseView();
			view.select(CourseView::NoSelection, -1);
			map()->setCourseView(view);
			return true;
		}
		if (mode != Select)
		{
			emit placed(mode);
			return true;
		}
		return false;
	default:
		return false;
	}
}


int CourseTool::updateDirtyRectImpl(QRectF& rect)
{
	// The area of all controls. There are marks for selected and unused elements.
	auto const& setting = map()->courseSetting();
	auto const radius = 2 * CourseLayer::symbolRadius(setting, CourseControl::Start);
	auto const include = [&](const MapCoordF& position) {
		rectIncludeSafe(rect, QRectF(position - MapCoordF(radius, radius), position + MapCoordF(radius, radius)));
	};
	for (auto const& control : setting.controls)
		include(MapCoordF(control.position));
	for (auto const& leg : setting.legs)
	{
		for (auto const& bend : leg.bends)
			include(MapCoordF(bend));
	}
	for (auto const& special : setting.specials)
	{
		for (auto const& coord : special.coords)
			include(MapCoordF(coord));
	}
	for (auto const& coord : new_coords)
		include(MapCoordF(coord));
	if (!new_coords.empty())
		include(cur_pos_map);
	if (dragged.type != Hit::Nothing)
	{
		include(cur_pos_map + drag_offset);
		for (auto const& point : draggedLine())
			include(point);
		if (dragged.type == Hit::Description)
			rectIncludeSafe(rect, CourseLayer::descriptionRect(cur_pos_map + drag_offset, *course(), items().size()));
	}
	return rect.isValid() ? 5 : -1;
}


void CourseTool::drawImpl(QPainter* painter, MapWidget* widget)
{
	auto const& setting = map()->courseSetting();
	auto const& view = map()->courseView();
	auto const items = this->items();
	auto const pixels_per_mm = widget->getMapView()->lengthToPixel(1000.0);
	auto const draw_circle = [&](const MapCoordF& position, CourseControl::Type type, double border) {
		auto const radius = CourseLayer::symbolRadius(setting, type) * pixels_per_mm + border;
		painter->drawEllipse(widget->mapToViewport(position), radius, radius);
	};
	auto const draw_line = [&](const std::vector<MapCoordF>& points, bool closed) {
		QPolygonF polygon;
		for (auto const& point : points)
			polygon.push_back(widget->mapToViewport(point));
		if (closed)
			painter->drawPolygon(polygon);
		else
			painter->drawPolyline(polygon);
	};
	
	painter->save();
	painter->setRenderHint(QPainter::Antialiasing);
	painter->setBrush(Qt::NoBrush);
	
	// Controls which are not part of the course can be added by clicking.
	if (course() && (mode == PlaceStart || mode == PlaceControl || mode == PlaceFinish))
	{
		painter->setPen(QPen(QColor(205, 120, 225, 200), 2 * scaleFactor()));
		for (auto const& control : setting.controls)
		{
			if (isVisible(items, control.code))
				continue;
			if (control.type == CourseControl::Start)
			{
				auto const center = MapCoordF(control.position);
				auto const radius = CourseLayer::symbolRadius(setting, control.type);
				draw_line({ center + MapCoordF(0, -radius), center + MapCoordF(0.866 * radius, 0.5 * radius), center + MapCoordF(-0.866 * radius, 0.5 * radius) }, true);
			}
			else
			{
				draw_circle(MapCoordF(control.position), control.type, 0);
			}
			auto const offset = CourseLayer::symbolRadius(setting, control.type) * pixels_per_mm;
			painter->drawText(widget->mapToViewport(MapCoordF(control.position)) + QPointF(0.7 * offset + 3, -0.7 * offset - 3), control.code);
		}
	}
	
	// The selection
	auto const highlight = QPen(QColor(255, 200, 0, 170), 6 * scaleFactor(), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
	painter->setPen(highlight);
	auto const index = std::size_t(view.selected);
	if (view.visible && view.selected >= 0)
	{
		switch (view.selection)
		{
		case CourseView::ItemSelected:
			if (index < items.size())
			{
				if (auto const* control = setting.findControl(items[index].code))
					draw_circle(MapCoordF(control->position), control->type, 4 * scaleFactor());
			}
			break;
		case CourseView::LegSelected:
			if (index + 1 < items.size())
				draw_line(setting.legPoints(items[index].code, items[index + 1].code), false);
			break;
		case CourseView::ControlSelected:
			if (index < setting.controls.size())
				draw_circle(MapCoordF(setting.controls[index].position), setting.controls[index].type, 4 * scaleFactor());
			break;
		case CourseView::SpecialSelected:
			if (index < setting.specials.size())
			{
				auto const& coords = setting.specials[index].coords;
				if (coords.size() == 1)
					draw_circle(MapCoordF(coords.front()), CourseControl::Control, 0);
				else
					draw_line(std::vector<MapCoordF>(begin(coords), end(coords)), false);
			}
			break;
		case CourseView::NoSelection:
			break;
		}
	}
	
	// The changes in progress
	painter->setPen(QPen(QColor(active_color), 2 * scaleFactor()));
	auto const position = cur_pos_map + drag_offset;
	switch (dragged.type)
	{
	case Hit::Control:
		if (auto const* control = setting.findControl(dragged.code))
			draw_circle(position, control->type, 0);
		break;
	case Hit::Label:
		draw_circle(position, CourseControl::Control, -0.5 * CourseLayer::symbolRadius(setting, CourseControl::Control) * pixels_per_mm);
		break;
	case Hit::Description:
		{
			auto const rect = CourseLayer::descriptionRect(position, *course(), items.size());
			draw_line({ MapCoordF(rect.topLeft()), MapCoordF(rect.topRight()), MapCoordF(rect.bottomRight()), MapCoordF(rect.bottomLeft()) }, true);
		}
		break;
	case Hit::Leg:
	case Hit::Special:
		{
			auto const points = draggedLine();
			if (points.size() == 1)
				draw_circle(points.front(), CourseControl::Control, 0);
			else
				draw_line(points, false);
		}
		break;
	case Hit::Nothing:
		break;
	}
	if (!new_coords.empty())
	{
		std::vector<MapCoordF> points(begin(new_coords), end(new_coords));
		points.push_back(cur_pos_map);
		draw_line(points, false);
	}
	painter->restore();
}


void CourseTool::updateStatusText()
{
	QString text;
	switch (mode)
	{
	case Select:
		text = tr("<b>Click</b>: Select a control or leg. <b>Drag</b>: Move controls and numbers, bend legs. ");
		switch (map()->courseView().selection)
		{
		case CourseView::ItemSelected:
			text += tr("<b>Del</b>: Remove the control from the course. ");
			break;
		case CourseView::LegSelected:
			text += tr("<b>Del</b>: Remove the bends. ");
			break;
		case CourseView::ControlSelected:
			text += tr("<b>Del</b>: Delete the control from all courses. ");
			break;
		case CourseView::SpecialSelected:
			text += tr("<b>Del</b>: Delete. ");
			break;
		case CourseView::NoSelection:
			break;
		}
		break;
	case PlaceStart:
	case PlaceControl:
	case PlaceFinish:
		text = course()
		       ? tr("<b>Click</b>: Add a new or existing control to the course. <b>Drag</b>: Move. <b>Del</b>: Remove the last control. ")
		       : tr("<b>Click</b>: Add a new control. Select a course to add controls to it. <b>Drag</b>: Move. ");
		break;
	case PlaceDescription:
		text = course()
		       ? tr("<b>Click</b>: Place the control description of the course. ")
		       : tr("Select a course to place its control description. ");
		break;
	case PlaceSpecial:
		text = new_coords.empty()
		       ? (course() ? tr("<b>Click</b>: Draw for this course only. ") : tr("<b>Click</b>: Draw for all courses. "))
		       : tr("<b>Click</b>: Add a point. <b>Right click</b>, <b>double click</b> or <b>Enter</b>: Finish. <b>Esc</b>: Cancel. ");
		break;
	}
	setStatusBarText(text);
}


void CourseTool::objectSelectionChangedImpl()
{
	// Nothing
}


}  // namespace OpenOrienteering
