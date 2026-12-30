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

#ifndef OPENORIENTEERING_MAP_LIVELOX_FEATURE_H
#define OPENORIENTEERING_MAP_LIVELOX_FEATURE_H

#include <QtGlobal>
#include <QObject>
#include <QPointer>
#include <QString>

class QAction;
class QComboBox;
class QDateTimeEdit;
class QDialog;
class QLabel;
class QLineEdit;
class QPushButton;

namespace OpenOrienteering {

class LiveloxClient;
struct LiveloxPackage;
class MapEditorController;


/**
 * Provides the user interface for sending map and courses to Livelox.
 */
class MapLiveloxFeature : public QObject
{
	Q_OBJECT
public:
	MapLiveloxFeature(MapEditorController& controller);
	
	~MapLiveloxFeature() override;
	
	QAction* showAction() { return show_action; }
	
	/** Saves the files for a manual upload, and the world file of the map. */
	static bool saveFiles(const LiveloxPackage& package, const QString& directory, QString* error);
	
private:
	void showDialog();
	
	/** Returns false if there is an error, after displaying it. */
	bool makePackage(LiveloxPackage& package);
	
	void saveFilesClicked();
	
	void uploadClicked();
	
	void setActive(bool active);
	
	MapEditorController& controller;
	QAction* show_action;                  // child of this
	LiveloxClient* client;                 // child of this
	QPointer<QDialog> dialog;              // child of the controller's window
	QLineEdit* name_edit = nullptr;        // child of dialog
	QDateTimeEdit* start_edit = nullptr;   // child of dialog
	QDateTimeEdit* end_edit = nullptr;     // child of dialog
	QLineEdit* organiser_edit = nullptr;   // child of dialog
	QLineEdit* country_edit = nullptr;     // child of dialog
	QComboBox* level_box = nullptr;        // child of dialog
	QComboBox* type_box = nullptr;         // child of dialog
	QLineEdit* client_edit = nullptr;      // child of dialog
	QLabel* status_label = nullptr;        // child of dialog
	QPushButton* upload_button = nullptr;  // child of dialog
	
	Q_DISABLE_COPY(MapLiveloxFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_LIVELOX_FEATURE_H
