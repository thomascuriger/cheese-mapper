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

#include "share_server.h"

#include <QAbstractSocket>
#include <QChar>
#include <QLatin1Char>
#include <QLatin1String>
#include <QList>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>


namespace OpenOrienteering {

namespace {

constexpr int max_header = 16 * 1024;
constexpr int max_connections = 16;
constexpr int idle_timeout = 60000;  // ms

}  // namespace


ShareServer::ShareServer(QObject* parent)
: QObject(parent)
, server(new QTcpServer(this))
{
	connect(server, &QTcpServer::newConnection, this, &ShareServer::acceptConnections);
}

ShareServer::~ShareServer()
{
	close();
}


// static
QVector<QHostAddress> ShareServer::localAddresses()
{
	QVector<QHostAddress> preferred;
	QVector<QHostAddress> others;
	for (auto const& network : QNetworkInterface::allInterfaces())
	{
		auto const flags = network.flags();
		if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning) || flags.testFlag(QNetworkInterface::IsLoopBack))
			continue;
		auto const is_physical = network.type() == QNetworkInterface::Wifi || network.type() == QNetworkInterface::Ethernet;
		auto const is_virtual = network.humanReadableName().contains(QLatin1String("vEthernet")) || network.humanReadableName().contains(QLatin1String("Virtual"));
		for (auto const& entry : network.addressEntries())
		{
			auto const address = entry.ip();
			if (address.protocol() != QAbstractSocket::IPv4Protocol)
				continue;
			// Addresses which can't be reached from the internet
			if (!address.isInSubnet(QHostAddress(QStringLiteral("192.168.0.0")), 16)
			    && !address.isInSubnet(QHostAddress(QStringLiteral("10.0.0.0")), 8)
			    && !address.isInSubnet(QHostAddress(QStringLiteral("172.16.0.0")), 12))
				continue;
			if (is_physical && !is_virtual)
				preferred.push_back(address);
			else
				others.push_back(address);
		}
	}
	return preferred + others;
}


void ShareServer::setFile(const QString& name, const QByteArray& data)
{
	file_name = safeFileName(name);
	file_data = data;
}


bool ShareServer::listen(const QHostAddress& address)
{
	close();
	quint32 random[4];
	QRandomGenerator::system()->fillRange(random);
	token = QByteArray(reinterpret_cast<const char*>(random), sizeof(random)).toHex();
	return server->listen(address);
}


void ShareServer::close()
{
	server->close();
	auto const sockets = requests.keys();
	requests.clear();
	for (auto* socket : sockets)
	{
		socket->disconnect(this);
		socket->abort();
		socket->deleteLater();
	}
}


QString ShareServer::errorString() const
{
	return server->errorString();
}


QUrl ShareServer::url() const
{
	if (!server->isListening())
		return {};
	QUrl url;
	url.setScheme(QStringLiteral("http"));
	url.setHost(server->serverAddress().toString());
	url.setPort(server->serverPort());
	url.setPath(QLatin1Char('/') + QString::fromLatin1(token) + QLatin1Char('/'));
	return url;
}


// static
QString ShareServer::safeFileName(QString name)
{
	name.replace(QLatin1Char('\\'), QLatin1Char('/'));
	name = name.mid(name.lastIndexOf(QLatin1Char('/')) + 1);
	for (auto& c : name)
	{
		if (!c.isLetterOrNumber() && !QString::fromLatin1(" ._-()").contains(c))
			c = QLatin1Char('_');
	}
	while (name.startsWith(QLatin1Char('.')))
		name.remove(0, 1);
	name = name.right(120).trimmed();
	return name.isEmpty() ? QStringLiteral("map.omap") : name;
}


void ShareServer::acceptConnections()
{
	while (auto* socket = server->nextPendingConnection())
	{
		if (requests.size() >= max_connections)
		{
			socket->abort();
			socket->deleteLater();
			continue;
		}
		requests.insert(socket, {});
		auto* timer = new QTimer(socket);
		timer->setSingleShot(true);
		connect(timer, &QTimer::timeout, socket, &QTcpSocket::abort);
		connect(socket, &QTcpSocket::bytesWritten, timer, [timer]() { timer->start(idle_timeout); });
		connect(socket, &QTcpSocket::readyRead, timer, [timer]() { timer->start(idle_timeout); });
		timer->start(idle_timeout);
		connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { readData(socket); });
		connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
			requests.remove(socket);
			socket->deleteLater();
		});
	}
}


void ShareServer::readData(QTcpSocket* socket)
{
	auto it = requests.find(socket);
	if (it == requests.end())
		return;
	auto& request = *it;
	if (request.is_finished)
	{
		socket->readAll();  // Ignored
		return;
	}
	request.buffer += socket->readAll();
	if (request.body_size < 0 && !parseHeader(socket, request))
		return;
	if (request.buffer.size() < request.body_size)
		return;
	request.is_finished = true;
	auto const complete_request = request;  // The connection may be removed at any time.
	request.buffer.clear();
	handleRequest(socket, complete_request);
}


bool ShareServer::parseHeader(QTcpSocket* socket, Request& request)
{
	auto const end = request.buffer.indexOf("\r\n\r\n");
	if (end < 0 || end > max_header)
	{
		if (request.buffer.size() > max_header)
		{
			request.is_finished = true;
			respond(socket, "431 Request Header Fields Too Large", {});
		}
		return false;
	}
	auto const lines = request.buffer.left(end).split('\n');
	request.buffer.remove(0, end + 4);
	auto const first_line = lines.front().trimmed().split(' ');
	if (first_line.size() != 3)
	{
		request.is_finished = true;
		respond(socket, "400 Bad Request", {});
		return false;
	}
	request.method = first_line[0];
	request.path = first_line[1];
	
	qint64 size = 0;
	auto is_valid = true;
	auto expects_continue = false;
	for (int i = 1; i < lines.size(); ++i)
	{
		auto const colon = lines[i].indexOf(':');
		auto const name = lines[i].left(colon).trimmed().toLower();
		auto const value = lines[i].mid(colon + 1).trimmed();
		if (name == "content-length")
			size = value.toLongLong(&is_valid);
		else if (name == "transfer-encoding")
			is_valid = false;
		else if (name == "expect")
			expects_continue = value.toLower() == "100-continue";
		else if (name == "content-type" && value.toLower().startsWith("multipart/form-data"))
		{
			auto const pos = value.toLower().indexOf("boundary=");
			if (pos >= 0)
			{
				request.boundary = value.mid(pos + 9);
				if (request.boundary.startsWith('"'))
					request.boundary = request.boundary.mid(1, request.boundary.indexOf('"', 1) - 1);
				else if (request.boundary.contains(';'))
					request.boundary.truncate(request.boundary.indexOf(';'));
			}
		}
	}
	
	// Large uploads are only accepted with a valid token.
	auto const is_known = request.path.startsWith("/" + token + "/");
	const char* error = nullptr;
	if (!is_known)
		error = "404 Not Found";
	else if (!is_valid || size < 0)
		error = "400 Bad Request";
	else if (size > max_upload)
		error = "413 Payload Too Large";
	if (error)
	{
		request.is_finished = true;
		respond(socket, error, QByteArray("<!DOCTYPE html><p>") + error + "</p>");
		return false;
	}
	request.body_size = size;
	if (expects_continue)
		socket->write("HTTP/1.1 100 Continue\r\n\r\n");
	return true;
}


void ShareServer::handleRequest(QTcpSocket* socket, const Request& request)
{
	auto const path = request.path.mid(token.size() + 2);
	if (request.method == "GET" && path.isEmpty())
	{
		respond(socket, "200 OK", page());
	}
	else if (request.method == "GET" && path == "map")
	{
		auto const encoded_name = QUrl::toPercentEncoding(file_name);
		respond(socket, "200 OK", file_data, "Content-Type: application/octet-stream\r\n"
		                                     "Content-Disposition: attachment; filename*=UTF-8''" + encoded_name + "\r\n");
		emit downloaded(QHostAddress(socket->peerAddress().toIPv4Address()).toString());
	}
	else if (request.method == "POST" && path == "upload")
	{
		handleUpload(socket, request);
	}
	else
	{
		respond(socket, "404 Not Found", "<!DOCTYPE html><p>404 Not Found</p>");
	}
}


void ShareServer::handleUpload(QTcpSocket* socket, const Request& request)
{
	auto const delimiter = QByteArray("--" + request.boundary);
	auto const& body = request.buffer;
	auto pos = request.boundary.isEmpty() ? -1 : body.indexOf(delimiter);
	while (pos >= 0)
	{
		auto const header_begin = pos + delimiter.size();
		auto const header_end = body.indexOf("\r\n\r\n", header_begin);
		if (header_end < 0)
			break;
		auto const content_begin = header_end + 4;
		auto const content_end = body.indexOf("\r\n" + delimiter, content_begin);
		if (content_end < 0)
			break;
		auto const header = body.mid(header_begin, header_end - header_begin);
		auto const name_pos = header.indexOf("filename=\"");
		if (name_pos >= 0 && content_end > content_begin)
		{
			auto const name_begin = name_pos + 10;
			auto const name = QString::fromUtf8(header.mid(name_begin, header.indexOf('"', name_begin) - name_begin));
			auto const data = body.mid(content_begin, content_end - content_begin);
			respond(socket, "200 OK", page(tr("The file was sent. The changes can be merged on the computer now.")));
			emit received(safeFileName(name), data);
			return;
		}
		pos = content_end + 2;
	}
	respond(socket, "400 Bad Request", page(tr("No file was selected.")));
}


void ShareServer::respond(QTcpSocket* socket, const char* status, const QByteArray& content, const QByteArray& extra_header)
{
	QByteArray header = QByteArray("HTTP/1.1 ") + status + "\r\n";
	header += "Connection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n";
	header += "Content-Length: " + QByteArray::number(content.size()) + "\r\n";
	header += extra_header.isEmpty() ? QByteArray("Content-Type: text/html; charset=utf-8\r\n") : extra_header;
	socket->write(header + "\r\n");
	socket->write(content);
	socket->disconnectFromHost();
}


QByteArray ShareServer::page(const QString& message) const
{
	auto html = QStringLiteral(
	    "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
	    "<title>%1</title><style>body{font-family:sans-serif;max-width:32em;margin:2em auto;padding:0 1em;line-height:1.5}"
	    "a.b,button{display:block;width:100%;box-sizing:border-box;padding:.8em;margin:1em 0;border:0;border-radius:.4em;background:#1a5fb4;color:#fff;"
	    "font-size:1em;text-align:center;text-decoration:none}input{width:100%;padding:.5em 0}.m{background:#e6f3e6;padding:.8em;border-radius:.4em}</style></head><body>");
	html = html.arg(file_name.toHtmlEscaped());
	html += QLatin1String("<h1>") + file_name.toHtmlEscaped() + QLatin1String("</h1>");
	if (!message.isEmpty())
		html += QLatin1String("<p class=\"m\" role=\"status\">") + message.toHtmlEscaped() + QLatin1String("</p>");
	html += QLatin1String("<h2>") + tr("1. Get the map").toHtmlEscaped() + QLatin1String("</h2><a class=\"b\" href=\"map\">")
	        + tr("Download the map").toHtmlEscaped() + QLatin1String("</a><h2>")
	        + tr("2. Send back the changes").toHtmlEscaped() + QLatin1String("</h2><p>")
	        + tr("Keep the name of the file, so that the changes can be found.").toHtmlEscaped()
	        + QLatin1String("</p><form method=\"post\" action=\"upload\" enctype=\"multipart/form-data\"><label>")
	        + tr("Changed map:").toHtmlEscaped() + QLatin1String(" <input type=\"file\" name=\"file\" required></label><button>")
	        + tr("Send the map").toHtmlEscaped() + QLatin1String("</button></form></body></html>");
	return html.toUtf8();
}


}  // namespace OpenOrienteering
