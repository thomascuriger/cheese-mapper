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

#include <utility>
#include <vector>

#include <QObject>
#include <QString>

#include "core/map_coord.h"
#include "core/courses/course_setting.h"
#include "tools/tool_base.h"

class QAction;
class QKeyEvent;
class QMouseEvent;
class QPainter;
class QRectF;

namespace OpenOrienteering {

class MapEditorController;
class MapWidget;


/**
 * A tool for placing, selecting and moving the elements of courses.
 * 
 * New controls, and existing controls which are clicked, are inserted into the
 * displayed course after the selected control, or into the selected leg.
 */
class CourseTool : public MapEditorToolBase
{
Q_OBJECT
public:
	enum Mode
	{
		Select,
		PlaceStart,
		PlaceControl,
		PlaceFinish,
		PlaceDescription,
		PlaceSpecial
	};
	
	/** The parameter symbol is the number of the symbol for PlaceSpecial. */
	CourseTool(MapEditorController* editor, QAction* tool_action, Mode mode, const QString& symbol = {});
	~CourseTool() override;
	
	/** Removes the selected element from the course, or deletes it if all controls are displayed. */
	static bool deleteSelected(Map& map);
	
signals:
	/** An element was placed which normally exists only once. */
	void placed(int mode);
	
protected:
	void initImpl() override;
	bool mousePressEvent(QMouseEvent* event, const MapCoordF& map_coord, MapWidget* widget) override;
	bool mouseDoubleClickEvent(QMouseEvent* event, const MapCoordF& map_coord, MapWidget* widget) override;
	void clickRelease() override;
	void mouseMove() override;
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
	/// The element at the position of the cursor
	struct Hit
	{
		enum Type { Nothing, Control, Label, Leg, Description, Special };
		Type type = Nothing;
		QString code;       ///< for controls and labels
		int index = -1;     ///< for legs and other elements
		int bend = -1;      ///< for legs: the bend, or -1
		int segment = 0;    ///< for legs: the number of bends before the position
	};
	
	Hit hitTest(const MapCoordF& position) const;
	
	double tolerance() const;
	
	/** The displayed course, or nullptr */
	const Course* course() const;
	
	/** The controls of the displayed variation */
	std::vector<CourseItem> items() const;
	
	/** The first and last index of the items in the displayed part of the map. */
	std::pair<int, int> visibleRange(const std::vector<CourseItem>& items) const;
	
	/** Returns true if the control is displayed as part of the course. */
	bool isVisible(const std::vector<CourseItem>& items, const QString& code) const;
	
	void selectAt(const MapCoordF& position);
	void place();
	void placeControl(const QString& code, CourseSetting setting);
	void finishSpecial();
	void courseChanged();
	
	/** The points of the line which is changed by dragging */
	std::vector<MapCoordF> draggedLine() const;
	
	Mode mode;
	QString symbol;
	Hit dragged;
	bool drag_places_element = false;     ///< The cursor was moved a bit while clicking.
	MapCoordF drag_offset;                ///< From the cursor to the moved element's position
	std::vector<MapCoord> new_coords;     ///< The line or area which is being drawn
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_TOOL_H
