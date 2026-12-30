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

#ifndef OPENORIENTEERING_COURSE_TOOL_H
#define OPENORIENTEERING_COURSE_TOOL_H

#include <QObject>
#include <QString>

#include "core/map_coord.h"
#include "tools/tool_base.h"

class QAction;
class QKeyEvent;
class QPainter;
class QRectF;

namespace OpenOrienteering {

class MapEditorController;
class MapWidget;


/**
 * A tool for placing and moving controls and control descriptions.
 * 
 * New controls, and existing controls which are clicked, are added to the
 * displayed course.
 */
class CourseTool : public MapEditorToolBase
{
Q_OBJECT
public:
	enum Mode
	{
		PlaceStart,
		PlaceControl,
		PlaceFinish,
		PlaceDescription
	};
	
	CourseTool(MapEditorController* editor, QAction* tool_action, Mode mode);
	~CourseTool() override;
	
protected:
	void clickRelease() override;
	void dragStart() override;
	void dragMove() override;
	void dragFinish() override;
	void dragCanceled() override;
	bool keyPress(QKeyEvent* event) override;
	
	int updateDirtyRectImpl(QRectF& rect) override;
	void drawImpl(QPainter* painter, MapWidget* widget) override;
	void updateStatusText() override;
	void objectSelectionChangedImpl() override;
	
private:
	/** Returns the code of the control at the position, or an empty string. */
	QString controlAt(const MapCoordF& position) const;
	
	/** Returns true if the displayed control description covers the position. */
	bool descriptionAt(const MapCoordF& position) const;
	
	Mode mode;
	QString selected_code;      ///< The control which was clicked or moved most recently
	QString dragged_code;       ///< The control which is being moved
	bool dragging_description = false;
	MapCoordF drag_offset;      ///< From the cursor to the moved element's position
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_TOOL_H
