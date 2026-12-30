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

#include "course_undo.h"

#include <QLatin1String>
#include <QXmlStreamReader>

#include "core/map.h"

namespace OpenOrienteering {

CourseUndoStep::CourseUndoStep(Map* map)
: UndoStep(CourseUndoStepType, map)
, setting(map->courseSetting())
{}

CourseUndoStep::~CourseUndoStep() = default;


UndoStep* CourseUndoStep::undo()
{
	auto* redo_step = new CourseUndoStep(map);
	map->setCourseSetting(setting);
	return redo_step;
}


void CourseUndoStep::saveImpl(QXmlStreamWriter& xml) const
{
	UndoStep::saveImpl(xml);
	setting.save(xml);
}

void CourseUndoStep::loadImpl(QXmlStreamReader& xml, SymbolDictionary& symbol_dict)
{
	if (xml.name() == QLatin1String("courses"))
		setting = CourseSetting::load(xml);
	else
		UndoStep::loadImpl(xml, symbol_dict);
}


}  // namespace OpenOrienteering
