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

#ifndef OPENORIENTEERING_MAP_CHECK_FEATURE_H
#define OPENORIENTEERING_MAP_CHECK_FEATURE_H

#include <vector>

#include <QObject>
#include <QPointer>
#include <QString>

#include "core/objects/object_checks.h"

class QAction;
class QCheckBox;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QTreeWidget;

namespace OpenOrienteering {

class MapEditorController;

/**
 * Provides an interactive feature for finding and fixing problems in the map.
 * 
 * The check covers the current map part. Selecting an item in the list of
 * problems selects the object in the map.
 */
class MapCheckFeature : public QObject
{
	Q_OBJECT
public:
	MapCheckFeature(MapEditorController& controller);
	
	~MapCheckFeature() override;
	
	void setEnabled(bool enabled);
	
	QAction* showDialogAction() { return show_action; }
	
	/** Returns the translated name of the type of problem. */
	static QString problemName(ObjectProblem::Type type);
	
	/**
	 * Fixes all problems of the given types in the current map part.
	 * 
	 * Returns the number of problems which are gone.
	 */
	static int fixProblems(MapEditorController& controller, const ObjectCheckOptions& options);
	
private:
	void showDialog();
	
	ObjectCheckOptions options() const;
	
	void check();
	
	void fix();
	
	void showProblem();
	
	
	struct TypeItem
	{
		ObjectProblem::Type type;
		QCheckBox* check_box;        // child of dialog
	};
	
	MapEditorController& controller;
	QPointer<QDialog> dialog;        // child of controller's window
	std::vector<TypeItem> type_items;
	QDoubleSpinBox* tolerance_edit = nullptr;  // child of dialog
	QDoubleSpinBox* gap_edit = nullptr;        // child of dialog
	QTreeWidget* problem_list = nullptr;       // child of dialog
	QLabel* summary = nullptr;                 // child of dialog
	QPushButton* fix_button = nullptr;         // child of dialog
	QAction* show_action = nullptr;            // child of this
	std::vector<ObjectProblem> problems;
	
	Q_DISABLE_COPY(MapCheckFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_CHECK_FEATURE_H
