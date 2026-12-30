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

#ifndef OPENORIENTEERING_MAP_COMPARE_FEATURE_H
#define OPENORIENTEERING_MAP_COMPARE_FEATURE_H

#include <memory>
#include <vector>

#include <QObject>
#include <QPointer>
#include <QString>

#include "core/map_diff.h"

class QAction;
class QDialog;
class QLabel;
class QPushButton;
class QTreeWidget;

namespace OpenOrienteering {

class Map;
class MapEditorController;

/**
 * Provides an interactive feature for comparing and merging versions of a map.
 * 
 * Comparing lists the differences between the current map and another file.
 * Merging takes over the changes which were made to a copy of the map, e.g. on
 * a mobile device. It needs the original file from which both versions started.
 */
class MapCompareFeature : public QObject
{
	Q_OBJECT
public:
	MapCompareFeature(MapEditorController& controller);
	
	~MapCompareFeature() override;
	
	QAction* compareAction() { return compare_action; }
	
	QAction* mergeAction() { return merge_action; }
	
	/**
	 * Merges the changes from another file, relative to the given original version.
	 * 
	 * If the path of the original version is empty, the user is asked for it.
	 */
	void mergeFile(const QString& base_path, const QString& path);
	
	/** Applies the differences to the controller's map, with undo. */
	static void apply(MapEditorController& controller, const Map& other, const std::vector<MapDifference>& differences);
	
private:
	void compare();
	
	void merge();
	
	std::unique_ptr<Map> openMap(const QString& title);
	
	/** Loads the map. If it is not suitable, displays an error and returns nullptr. */
	std::unique_ptr<Map> loadMap(const QString& path);
	
	void mergeMaps(const Map& base, std::unique_ptr<Map> map);
	
	void showDialog(const QString& title);
	
	void addItems(const std::vector<MapDifference>& differences, bool conflicts);
	
	void showDifference();
	
	void takeOver();
	
	/** Returns false if the current map was changed so that the list is outdated. */
	bool isValid(const MapDifference& difference) const;
	
	
	MapEditorController& controller;
	std::unique_ptr<Map> other_map;
	std::vector<MapDifference> differences;  ///< Same order as in the list
	QPointer<QDialog> dialog;                // child of controller's window
	QTreeWidget* list = nullptr;             // child of dialog
	QLabel* summary = nullptr;               // child of dialog
	QPushButton* apply_button = nullptr;     // child of dialog
	QAction* compare_action = nullptr;       // child of this
	QAction* merge_action = nullptr;         // child of this
	
	Q_DISABLE_COPY(MapCompareFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_COMPARE_FEATURE_H
