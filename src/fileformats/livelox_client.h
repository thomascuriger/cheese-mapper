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

#ifndef OPENORIENTEERING_LIVELOX_CLIENT_H
#define OPENORIENTEERING_LIVELOX_CLIENT_H

#include <cstddef>
#include <functional>
#include <vector>

#include <QtGlobal>
#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QTimer>
#include <QUrl>

class QNetworkReply;
class QTcpServer;

namespace OpenOrienteering {

class Map;


/// The data of an event for Livelox
struct LiveloxEvent
{
	QString name;
	QDateTime start;
	QDateTime end;
	QString organiser;  ///< optional
	QString country;    ///< ISO 3166-1 alpha-3 code, optional
	QString level;      ///< club, local, regional, national, international
	bool relay = false;
};


/// A file which belongs to the event
struct LiveloxFile
{
	QString name;
	QByteArray data;
};


/// Everything which is needed for creating an event
struct LiveloxPackage
{
	QJsonObject event;
	std::vector<LiveloxFile> files;
	QByteArray world_file;  ///< For using the map image in other programs
};


/**
 * Uploads the map and the courses to Livelox.
 * 
 * This is an implementation of the documented interface for creating events,
 * https://www.livelox.com/Documentation/Api/EventIntegration.
 * The user logs in by the web browser. The program doesn't get the password.
 * The client ID and the redirect address must be registered at Livelox.
 */
class LiveloxClient : public QObject
{
	Q_OBJECT
public:
	explicit LiveloxClient(QObject* parent = nullptr);
	~LiveloxClient() override;
	
	/** Draws the map without courses. */
	static QImage mapImage(Map& map, QRectF* extent);
	
	/**
	 * Creates the description of the event, the map image, and the course data.
	 * 
	 * If there is an error, the result has got no files.
	 */
	static LiveloxPackage createPackage(Map& map, const LiveloxEvent& event, QString* error);
	
	/** The address of the service. It is only changed for testing. */
	void setServiceUrl(const QUrl& url) { service_url = url; }
	
	void setClientId(const QString& id);
	
	/** The local port for the answer from the web browser */
	void setPort(quint16 value) { port = value; }
	
	static QString redirectUri(quint16 port);
	
	bool isActive() const { return active; }
	
	/** Starts the upload. The result will be reported by signals. */
	void upload(const LiveloxPackage& package);
	
	void cancel();
	
signals:
	/** The user must log in on this page. */
	void loginRequired(const QUrl& url);
	
	void progress(const QString& text);
	
	/** The user must check and publish the event on this page. */
	void finished(const QUrl& url);
	
	void failed(const QString& error);
	
private:
	void login();
	void handleRedirect();
	void requestToken(const QByteArray& code);
	void createEvent();
	void uploadFile(std::size_t index);
	void validate();
	
	QNetworkRequest request(const QString& path) const;
	void handleReply(QNetworkReply* reply, const std::function<void (const QByteArray&)>& handler);
	void fail(const QString& error);
	void stop();
	
	QNetworkAccessManager network;
	QUrl service_url = QUrl(QStringLiteral("https://api.livelox.com"));
	QString client_id;
	quint16 port = 52700;
	QTcpServer* redirect_server = nullptr;  // child of this
	QPointer<QNetworkReply> current_reply;
	QTimer login_timer;
	QByteArray verifier;
	QByteArray state;
	QByteArray access_token;    ///< Only kept in memory
	QDateTime token_expiry;
	LiveloxPackage package;
	QString event_id;
	QUrl import_url;
	bool active = false;
	
	Q_DISABLE_COPY(LiveloxClient)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_LIVELOX_CLIENT_H
