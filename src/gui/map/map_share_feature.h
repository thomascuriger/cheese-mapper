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

#ifndef OPENORIENTEERING_MAP_SHARE_FEATURE_H
#define OPENORIENTEERING_MAP_SHARE_FEATURE_H

#include <QtGlobal>
#include <QByteArray>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QString>

class QAction;
class QComboBox;
class QDialog;
class QLabel;
class QListWidget;
class QPushButton;

namespace OpenOrienteering {

class MapCompareFeature;
class MapEditorController;
class ShareServer;


/**
 * Exchanges the map with mobile devices in the local network.
 * 
 * Each shared version is saved in the application's data directory. The name of
 * the shared file identifies this version. When the changed map is sent back,
 * it is merged with regard to this version.
 */
class MapShareFeature : public QObject
{
	Q_OBJECT
public:
	MapShareFeature(MapEditorController& controller, MapCompareFeature& compare_feature);
	
	~MapShareFeature() override;
	
	QAction* showAction() { return show_action; }
	
	/** The directory for shared versions and received files */
	static QString storageDirectory();
	
	/** Saves a shared version. Returns the path, or an empty string on errors. */
	static QString storeVersion(const QString& directory, const QString& map_name, const QByteArray& data);
	
	/** Returns the path of the shared version for the name of a received file, or an empty string. */
	static QString findVersion(const QString& directory, const QString& file_name);
	
	/** Saves a received file, without replacing existing files. */
	static QString storeReceived(const QString& directory, const QString& file_name, const QByteArray& data);
	
	static QPixmap qrCode(const QByteArray& text, int module_size);
	
private:
	void showDialog();
	
	void startServer();
	
	void fileReceived(const QString& file_name, const QByteArray& data);
	
	void merge();
	
	MapEditorController& controller;
	MapCompareFeature& compare_feature;
	QAction* show_action;               // child of this
	ShareServer* server;                // child of this
	QPointer<QDialog> dialog;           // child of the controller's window
	QComboBox* address_box = nullptr;   // child of dialog
	QLabel* code_label = nullptr;       // child of dialog
	QLabel* url_label = nullptr;        // child of dialog
	QListWidget* list = nullptr;        // child of dialog
	QPushButton* merge_button = nullptr; // child of dialog
	
	Q_DISABLE_COPY(MapShareFeature)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_MAP_SHARE_FEATURE_H
