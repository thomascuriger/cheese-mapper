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

#ifndef OPENORIENTEERING_MAP_LAYOUT_FEATURE_H
#define OPENORIENTEERING_MAP_LAYOUT_FEATURE_H

#include <memory>
#include <vector>

#include <QObject>

class QAction;
class QComboBox;
class QMenu;

namespace OpenOrienteering {

class MapCoordF;
class MapEditorController;
class Object;
class Symbol;

/**
 * Provides the user interface for inserting layout elements.
 * 
 * The elements are regular objects, made from the symbols of the map.
 */
class MapLayoutFeature : public QObject
{
	Q_OBJECT
public:
	MapLayoutFeature(MapEditorController& controller);
	
	~MapLayoutFeature() override;
	
	/** Adds the actions to the given menu. */
	void addActions(QMenu& menu);
	
	/** Adds the objects to the current map part, with undo, and selects them. */
	static void insert(MapEditorController& controller, std::vector<std::unique_ptr<Object>> objects);
	
private:
	void insertScaleBar();
	
	void insertLegend();
	
	void insertQrCode();
	
	/** Creates a list of the map's symbols of the given types. */
	QComboBox* makeSymbolBox(int types) const;
	
	const Symbol* selectedSymbol(const QComboBox* box) const;
	
	/** Returns the center of the visible section. */
	MapCoordF viewCenter() const;
	
	/** Displays an error if the map doesn't have a symbol of the given types. */
	bool requireSymbols(int types);
	
	MapEditorController& controller;
	QAction* scale_bar_action;  // child of this
	QAction* legend_action;     // child of this
	QAction* qr_code_action;    // child of this
	
	Q_DISABLE_COPY(MapLayoutFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_LAYOUT_FEATURE_H
