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

#ifndef OPENORIENTEERING_SHARE_SERVER_H
#define OPENORIENTEERING_SHARE_SERVER_H

#include <QtGlobal>
#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVector>

class QTcpServer;
class QTcpSocket;

namespace OpenOrienteering {


/**
 * A minimal web server for exchanging a single file with devices in the local network.
 * 
 * The browser of the other device gets a page with a link for the download, and
 * a form for sending a file. The address contains a random token. Without this
 * token, all requests are refused. The data is not encrypted.
 */
class ShareServer : public QObject
{
	Q_OBJECT
public:
	/** The maximum size of received files */
	static constexpr qint64 max_upload = 200 * 1024 * 1024;
	
	explicit ShareServer(QObject* parent = nullptr);
	~ShareServer() override;
	
	/** Returns the IPv4 addresses of this computer in local networks. */
	static QVector<QHostAddress> localAddresses();
	
	/** Sets the file which can be downloaded. */
	void setFile(const QString& name, const QByteArray& data);
	
	/** Starts the server. A previous address becomes invalid. */
	bool listen(const QHostAddress& address);
	
	void close();
	
	QString errorString() const;
	
	/** The address of the page, or an empty URL if the server isn't running. */
	QUrl url() const;
	
	/** Returns a file name without path and special characters. */
	static QString safeFileName(QString name);
	
signals:
	void downloaded(const QString& peer);
	
	void received(const QString& file_name, const QByteArray& data);
	
private:
	struct Request
	{
		QByteArray buffer;
		QByteArray method;
		QByteArray path;
		QByteArray boundary;
		qint64 body_size = -1;   ///< -1 until the header is complete
		bool is_finished = false;
	};
	
	void acceptConnections();
	void readData(QTcpSocket* socket);
	bool parseHeader(QTcpSocket* socket, Request& request);
	void handleRequest(QTcpSocket* socket, const Request& request);
	void handleUpload(QTcpSocket* socket, const Request& request);
	void respond(QTcpSocket* socket, const char* status, const QByteArray& content, const QByteArray& extra_header = {});
	QByteArray page(const QString& message = {}) const;
	
	QTcpServer* server;    // child of this
	QHash<QTcpSocket*, Request> requests;
	QByteArray token;
	QString file_name;
	QByteArray file_data;
	
	Q_DISABLE_COPY(ShareServer)
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_SHARE_SERVER_H
