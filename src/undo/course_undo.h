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

#ifndef OPENORIENTEERING_COURSE_UNDO_H
#define OPENORIENTEERING_COURSE_UNDO_H

#include "core/courses/course_setting.h"
#include "undo/undo.h"

namespace OpenOrienteering {

/** Restores the previous state of all controls and courses. */
class CourseUndoStep : public UndoStep
{
public:
	/** Remembers the map's current state. */
	explicit CourseUndoStep(Map* map);
	
	~CourseUndoStep() override;
	
	UndoStep* undo() override;
	
protected:
	void saveImpl(QXmlStreamWriter& xml) const override;
	void loadImpl(QXmlStreamReader& xml, SymbolDictionary& symbol_dict) override;
	
private:
	CourseSetting setting;
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_UNDO_H
