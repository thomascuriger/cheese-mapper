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

#include <Qt>
#include <QtGlobal>
#include <QCursor>
#include <QKeyEvent>
#include <QLatin1String>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QRectF>

#include "core/courses/course_layer.h"
#include "core/courses/course_setting.h"
#include "core/map.h"
#include "core/map_view.h"
#include "gui/map/map_widget.h"
#include "util/util.h"


namespace OpenOrienteering {

CourseTool::CourseTool(MapEditorController* editor, QAction* tool_action, Mode mode)
: MapEditorToolBase(QCursor(QPixmap(QString::fromLatin1(":/images/cursor-crosshair.png")), 11, 11), Other, editor, tool_action)
, mode(mode)
{}

CourseTool::~CourseTool() = default;


QString CourseTool::controlAt(const MapCoordF& position) const
{
	auto const& setting = map()->courseSetting();
	auto best_distance = qMax(CourseLayer::controlRadius(setting), 0.001 * mapWidget()->getMapView()->pixelToLength(clickTolerance()));
	QString result;
	for (auto const& control : setting.controls)
	{
		auto const distance = MapCoordF(control.position).distanceTo(position);
		if (distance <= best_distance)
		{
			best_distance = distance;
			result = control.code;
		}
	}
	return result;
}


bool CourseTool::descriptionAt(const MapCoordF& position) const
{
	auto const& view = map()->courseView();
	auto const& courses = map()->courseSetting().courses;
	if (!view.show_description || view.course < 0 || std::size_t(view.course) >= courses.size())
		return false;
	auto const& course = courses[std::size_t(view.course)];
	if (!course.has_description_position)
		return false;
	auto const items = CourseSequence::parse(course.sequence).items(0);
	return CourseLayer::descriptionRect(MapCoordF(course.description_position), items).contains(position);
}


void CourseTool::clickRelease()
{
	auto setting = map()->courseSetting();
	auto const& view = map()->courseView();
	auto const has_course = view.course >= 0 && std::size_t(view.course) < setting.courses.size();
	if (mode == PlaceDescription)
	{
		if (!has_course)
			return;
		auto& course = setting.courses[std::size_t(view.course)];
		course.has_description_position = true;
		course.description_position = MapCoord(cur_pos_map);
		map()->changeCourseSetting(setting);
		return;
	}
	
	selected_code = controlAt(cur_pos_map);
	if (selected_code.isEmpty())
	{
		CourseControl control;
		control.type = mode == PlaceStart ? CourseControl::Start : (mode == PlaceFinish ? CourseControl::Finish : CourseControl::Control);
		control.code = setting.nextCode(control.type);
		control.position = MapCoord(cur_pos_map);
		selected_code = control.code;
		setting.controls.push_back(control);
	}
	else if (!has_course)
	{
		return;  // Nothing to do except from selecting the control
	}
	if (has_course)
		setting.appendToCourse(std::size_t(view.course), selected_code);
	map()->changeCourseSetting(setting);
	updateStatusText();
}


void CourseTool::dragStart()
{
	dragged_code = controlAt(click_pos_map);
	if (auto const* control = map()->courseSetting().findControl(dragged_code))
	{
		drag_offset = MapCoordF(control->position) - click_pos_map;
	}
	else if (descriptionAt(click_pos_map))
	{
		dragging_description = true;
		drag_offset = MapCoordF(map()->courseSetting().courses[std::size_t(map()->courseView().course)].description_position) - click_pos_map;
	}
}

void CourseTool::dragMove()
{
	updateDirtyRect();
}

void CourseTool::dragFinish()
{
	auto setting = map()->courseSetting();
	auto const position = MapCoord(cur_pos_map + drag_offset);
	if (auto* control = setting.findControl(dragged_code))
	{
		control->position = position;
		selected_code = dragged_code;
		map()->changeCourseSetting(setting);
	}
	else if (dragging_description)
	{
		setting.courses[std::size_t(map()->courseView().course)].description_position = position;
		map()->changeCourseSetting(setting);
	}
	dragCanceled();
}

void CourseTool::dragCanceled()
{
	dragged_code.clear();
	dragging_description = false;
	updateDirtyRect();
}


bool CourseTool::keyPress(QKeyEvent* event)
{
	if (event->key() != Qt::Key_Delete || !map()->courseSetting().findControl(selected_code))
		return false;
	auto setting = map()->courseSetting();
	setting.removeControl(selected_code);
	selected_code.clear();
	map()->changeCourseSetting(setting);
	updateStatusText();
	return true;
}


int CourseTool::updateDirtyRectImpl(QRectF& rect)
{
	if (dragged_code.isEmpty() && !dragging_description)
		return -1;
	auto const position = cur_pos_map + drag_offset;
	if (dragging_description)
	{
		auto const& course = map()->courseSetting().courses[std::size_t(map()->courseView().course)];
		rectIncludeSafe(rect, CourseLayer::descriptionRect(position, CourseSequence::parse(course.sequence).items(0)));
	}
	else
	{
		auto const radius = CourseLayer::controlRadius(map()->courseSetting());
		rectIncludeSafe(rect, QRectF(position - MapCoordF(radius, radius), position + MapCoordF(radius, radius)));
	}
	return 3;
}


void CourseTool::drawImpl(QPainter* painter, MapWidget* widget)
{
	if (dragged_code.isEmpty() && !dragging_description)
		return;
	QRectF rect;
	updateDirtyRectImpl(rect);
	auto const viewport_rect = QRectF(widget->mapToViewport(rect.topLeft()), widget->mapToViewport(rect.bottomRight()));
	painter->setRenderHint(QPainter::Antialiasing);
	painter->setPen(QPen(QColor(active_color), 2 * scaleFactor()));
	painter->setBrush(Qt::NoBrush);
	if (dragging_description)
		painter->drawRect(viewport_rect);
	else
		painter->drawEllipse(viewport_rect);
}


void CourseTool::updateStatusText()
{
	auto text = mode == PlaceDescription
	            ? tr("<b>Click</b>: Place the control description of the course. ")
	            : tr("<b>Click</b>: Add a new or existing control to the course. ");
	text += tr("<b>Drag</b>: Move. ");
	if (!selected_code.isEmpty())
		text += tr("<b>Del</b>: Delete control %1. ").arg(selected_code);
	setStatusBarText(text);
}

void CourseTool::objectSelectionChangedImpl()
{
	// Nothing
}


}  // namespace OpenOrienteering
