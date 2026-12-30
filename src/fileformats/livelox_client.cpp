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

#include "livelox_client.h"

#include <algorithm>
#include <cmath>

#include <Qt>
#include <QAbstractSocket>
#include <QBuffer>
#include <QCryptographicHash>
#include <QHostAddress>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLatin1Char>
#include <QLatin1String>
#include <QList>
#include <QNetworkReply>
#include <QPainter>
#include <QPoint>
#include <QRandomGenerator>
#include <QSizeF>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimeZone>
#include <QUrlQuery>
#include <QVariant>

#include "core/georeferencing.h"
#include "core/latlon.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "core/courses/course_setting.h"
#include "core/renderables/renderable.h"
#include "fileformats/course_data_export.h"


namespace OpenOrienteering {

namespace {

constexpr auto base64_options = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;
constexpr int login_timeout = 10 * 60 * 1000;  // ms
constexpr int transfer_timeout = 120 * 1000;   // ms

QByteArray randomText()
{
	quint32 random[8];
	QRandomGenerator::system()->fillRange(random);
	return QByteArray(reinterpret_cast<const char*>(random), sizeof(random)).toBase64(base64_options);
}

QString utcTime(const QDateTime& time)
{
	return time.toUTC().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssZ"));
}

}  // namespace


LiveloxClient::LiveloxClient(QObject* parent)
: QObject(parent)
{
	// Credentials and data must not be sent to other addresses.
	network.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
	login_timer.setSingleShot(true);
	connect(&login_timer, &QTimer::timeout, this, [this]() { fail(tr("The login was not completed in time.")); });
}

LiveloxClient::~LiveloxClient()
{
	stop();
}


// static
QImage LiveloxClient::mapImage(Map& map, QRectF* extent)
{
	auto const original_view = map.courseView();
	auto view = original_view;
	view.visible = false;
	map.setCourseView(view);
	
	*extent = map.calculateExtent();
	QImage image;
	if (!extent->isEmpty())
	{
		extent->adjust(-1, -1, 1, 1);
		// 12 pixels per mm (about 300 dpi), but at most 40 megapixels
		auto const scaling = std::min(12.0, std::sqrt(40e6 / (extent->width() * extent->height())));
		image = QImage(std::max(1, int(std::ceil(extent->width() * scaling))), std::max(1, int(std::ceil(extent->height() * scaling))), QImage::Format_RGB32);
		if (!image.isNull())
		{
			extent->setSize(QSizeF(image.width() / scaling, image.height() / scaling));
			image.fill(Qt::white);
			QPainter painter(&image);
			painter.setRenderHint(QPainter::Antialiasing);
			painter.scale(scaling, scaling);
			painter.translate(-extent->topLeft());
			RenderConfig config = { map, *extent, scaling, RenderConfig::NoOptions, 1.0 };
			map.draw(&painter, config);
		}
	}
	map.setCourseView(original_view);
	return image;
}


// static
LiveloxPackage LiveloxClient::createPackage(Map& map, const LiveloxEvent& event, QString* error)
{
	LiveloxPackage package;
	auto const& georef = map.getGeoreferencing();
	if (georef.getState() != Georeferencing::Geospatial)
	{
		*error = tr("The map must be georeferenced.");
		return package;
	}
	if (map.courseSetting().courses.empty())
	{
		*error = tr("There are no courses.");
		return package;
	}
	if (event.name.trimmed().isEmpty() || !event.start.isValid() || !(event.end > event.start))
	{
		*error = tr("The event needs a name, and an end after the start.");
		return package;
	}
	CourseDataExport const course_data(map);
	*error = course_data.check();
	if (!error->isEmpty())
		return package;
	
	QByteArray courses;
	QBuffer course_buffer(&courses);
	course_buffer.open(QIODevice::WriteOnly);
	QRectF extent;
	auto const image = mapImage(map, &extent);
	QByteArray map_data;
	QBuffer map_buffer(&map_data);
	map_buffer.open(QIODevice::WriteOnly);
	if (!course_data.writeIofXml(course_buffer) || image.isNull() || !image.save(&map_buffer, "PNG"))
	{
		*error = tr("Cannot create the files.");
		return package;
	}
	
	// The corners of the image
	QJsonArray positions;
	QJsonArray image_positions;
	for (auto const& corner : { QPoint(0, 0), QPoint(image.width(), 0), QPoint(image.width(), image.height()), QPoint(0, image.height()) })
	{
		auto const position = MapCoordF(extent.left() + extent.width() * corner.x() / image.width(),
		                                extent.top() + extent.height() * corner.y() / image.height());
		auto ok = false;
		auto const lat_lon = georef.toGeographicCoords(position, &ok);
		if (!ok)
		{
			*error = tr("The map must be georeferenced.");
			return package;
		}
		positions.append(QJsonObject{ { QStringLiteral("latitude"), lat_lon.latitude() }, { QStringLiteral("longitude"), lat_lon.longitude() } });
		image_positions.append(QJsonObject{ { QStringLiteral("x"), corner.x() }, { QStringLiteral("y"), corner.y() } });
	}
	
	// The world file refers to the center of the upper left pixel.
	auto const pixel_size = extent.width() / image.width();
	auto const projected = [&](double x, double y) {
		return georef.toProjectedCoords(MapCoordF(extent.left() + (x + 0.5) * pixel_size, extent.top() + (y + 0.5) * pixel_size));
	};
	auto const base = projected(0, 0);
	auto const x_step = (projected(image.width(), 0) - base) / image.width();
	auto const y_step = (projected(0, image.height()) - base) / image.height();
	for (auto value : { x_step.x(), x_step.y(), y_step.x(), y_step.y(), base.x(), base.y() })
		package.world_file += QByteArray::number(value, 'f', 10) + "\r\n";
	
	auto const map_name = QStringLiteral("map.png");
	auto const courses_name = QStringLiteral("courses.xml");
	auto& object = package.event;
	object.insert(QStringLiteral("name"), event.name.trimmed());
	object.insert(QStringLiteral("timeInterval"), QJsonObject{
	                  { QStringLiteral("start"), utcTime(event.start) },
	                  { QStringLiteral("end"), utcTime(event.end) } });
	object.insert(QStringLiteral("timeZone"), QString::fromLatin1(QTimeZone::systemTimeZoneId()));
	object.insert(QStringLiteral("type"), event.relay ? QStringLiteral("relay") : QStringLiteral("individual"));
	if (!event.level.isEmpty())
		object.insert(QStringLiteral("level"), event.level);
	if (!event.country.trimmed().isEmpty())
		object.insert(QStringLiteral("country"), event.country.trimmed().toUpper());
	if (!event.organiser.trimmed().isEmpty())
		object.insert(QStringLiteral("organisers"), QJsonArray{ QJsonObject{ { QStringLiteral("name"), event.organiser.trimmed() } } });
	object.insert(QStringLiteral("maps"), QJsonArray{ QJsonObject{
	                  { QStringLiteral("fileName"), map_name },
	                  { QStringLiteral("name"), event.name.trimmed() },
	                  { QStringLiteral("mapScale"), int(map.getScaleDenominator()) },
	                  { QStringLiteral("georeference"), QJsonObject{
	                        { QStringLiteral("coordinateMapping"), QJsonObject{
	                              { QStringLiteral("positions"), positions },
	                              { QStringLiteral("imagePositions"), image_positions } } } } } } });
	object.insert(QStringLiteral("courseDataFileNames"), QJsonArray{ courses_name });
	package.files.push_back({ map_name, map_data });
	package.files.push_back({ courses_name, courses });
	return package;
}


void LiveloxClient::setClientId(const QString& id)
{
	if (id != client_id)
		access_token.clear();
	client_id = id;
}


// static
QString LiveloxClient::redirectUri(quint16 port)
{
	return QString::fromLatin1("http://127.0.0.1:%1/").arg(port);
}


void LiveloxClient::upload(const LiveloxPackage& new_package)
{
	stop();
	package = new_package;
	active = true;
	if (access_token.isEmpty() || QDateTime::currentDateTimeUtc() > token_expiry)
		login();
	else
		createEvent();
}


void LiveloxClient::cancel()
{
	stop();
}


void LiveloxClient::stop()
{
	active = false;
	login_timer.stop();
	if (redirect_server)
	{
		redirect_server->close();
		redirect_server->deleteLater();
		redirect_server = nullptr;
	}
	if (current_reply)
	{
		auto* reply = current_reply.data();
		current_reply.clear();
		reply->disconnect(this);
		reply->abort();
		reply->deleteLater();
	}
}


void LiveloxClient::fail(const QString& error)
{
	stop();
	emit failed(error);
}


void LiveloxClient::login()
{
	redirect_server = new QTcpServer(this);
	if (!redirect_server->listen(QHostAddress::LocalHost, port))
	{
		fail(tr("Cannot wait for the login: %1").arg(redirect_server->errorString()));
		return;
	}
	connect(redirect_server, &QTcpServer::newConnection, this, &LiveloxClient::handleRedirect);
	
	// Authorization code flow with PKCE
	verifier = randomText();
	state = randomText();
	auto const challenge = QCryptographicHash::hash(verifier, QCryptographicHash::Sha256).toBase64(base64_options);
	QUrlQuery query;
	query.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
	query.addQueryItem(QStringLiteral("scope"), QStringLiteral("events.import"));
	query.addQueryItem(QStringLiteral("redirect_uri"), QString::fromLatin1(QUrl::toPercentEncoding(redirectUri(port))));
	query.addQueryItem(QStringLiteral("client_id"), QString::fromLatin1(QUrl::toPercentEncoding(client_id)));
	query.addQueryItem(QStringLiteral("state"), QString::fromLatin1(state));
	query.addQueryItem(QStringLiteral("code_challenge"), QString::fromLatin1(challenge));
	query.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
	auto url = service_url;
	url.setPath(QStringLiteral("/oauth2/authorize"));
	url.setQuery(query);
	login_timer.start(login_timeout);
	emit progress(tr("Waiting for the login in the web browser..."));
	emit loginRequired(url);
}


void LiveloxClient::handleRedirect()
{
	while (redirect_server && redirect_server->hasPendingConnections())
	{
		auto* socket = redirect_server->nextPendingConnection();
		connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
		connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
			if (!socket->canReadLine())
			{
				if (socket->bytesAvailable() > 16384)
					socket->abort();
				return;
			}
			auto const line = socket->readLine().trimmed().split(' ');
			auto const query = QUrlQuery(QUrl(QString::fromLatin1(line.value(1))));
			auto const code = query.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded).toLatin1();
			auto const error = query.queryItemValue(QStringLiteral("error"), QUrl::FullyDecoded);
			// Browsers may request other files, too.
			auto const is_valid = active && !state.isEmpty() && line.value(0) == "GET"
			                      && query.queryItemValue(QStringLiteral("state"), QUrl::FullyDecoded).toLatin1() == state
			                      && (!code.isEmpty() || !error.isEmpty());
			auto const text = is_valid ? tr("You can close this page and return to the map.") : tr("Unexpected request");
			auto const content = QByteArray("<!DOCTYPE html><meta charset=\"utf-8\"><p>" + text.toHtmlEscaped().toUtf8() + "</p>");
			socket->write(QByteArray(is_valid ? "HTTP/1.1 200 OK" : "HTTP/1.1 400 Bad Request")
			              + "\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: "
			              + QByteArray::number(content.size()) + "\r\n\r\n" + content);
			socket->disconnect(this);
			socket->setParent(this);  // The server is about to be deleted.
			socket->disconnectFromHost();
			if (!is_valid)
				return;
			state.clear();
			login_timer.stop();
			redirect_server->close();
			redirect_server->deleteLater();
			redirect_server = nullptr;
			if (code.isEmpty())
				fail(tr("The login failed: %1").arg(error));
			else
				requestToken(code);
		});
	}
}


QNetworkRequest LiveloxClient::request(const QString& path) const
{
	auto url = service_url;
	url.setPath(path);
	QNetworkRequest request(url);
	request.setTransferTimeout(transfer_timeout);
	if (!access_token.isEmpty())
		request.setRawHeader("Authorization", "Bearer " + access_token);
	return request;
}


void LiveloxClient::handleReply(QNetworkReply* reply, const std::function<void (const QByteArray&)>& handler)
{
	current_reply = reply;
	connect(reply, &QNetworkReply::finished, this, [this, reply, handler]() {
		reply->deleteLater();
		current_reply.clear();
		auto const data = reply->readAll();
		auto const status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300)
		{
			handler(data);
			return;
		}
		if (status == 401)
			access_token.clear();
		auto text = status == 0 ? reply->errorString() : tr("The server refused the request (%1).").arg(status);
		auto const details = QString::fromUtf8(data).simplified().left(500);
		if (!details.isEmpty() && !details.startsWith(QLatin1Char('<')))
			text += QLatin1Char('\n') + details;
		fail(text);
	});
}


void LiveloxClient::requestToken(const QByteArray& code)
{
	emit progress(tr("Logging in..."));
	access_token.clear();
	auto token_request = request(QStringLiteral("/oauth2/token"));
	token_request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
	QByteArray const body = "grant_type=authorization_code&code=" + QUrl::toPercentEncoding(QString::fromLatin1(code))
	                  + "&client_id=" + QUrl::toPercentEncoding(client_id)
	                  + "&redirect_uri=" + QUrl::toPercentEncoding(redirectUri(port))
	                  + "&code_verifier=" + verifier
	                  + "&scope=events.import";
	handleReply(network.post(token_request, body), [this](const QByteArray& data) {
		auto const object = QJsonDocument::fromJson(data).object();
		access_token = object.value(QLatin1String("access_token")).toString().toUtf8();
		// 1 minute of reserve
		token_expiry = QDateTime::currentDateTimeUtc().addSecs(object.value(QLatin1String("expires_in")).toInt(3600) - 60);
		if (access_token.isEmpty())
			fail(tr("Unexpected answer from the server."));
		else
			createEvent();
	});
}


void LiveloxClient::createEvent()
{
	emit progress(tr("Creating the event..."));
	auto event_request = request(QStringLiteral("/importableEvents"));
	event_request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
	handleReply(network.post(event_request, QJsonDocument(package.event).toJson(QJsonDocument::Compact)), [this](const QByteArray& data) {
		auto const object = QJsonDocument::fromJson(data).object();
		event_id = object.value(QLatin1String("id")).toVariant().toString();
		import_url = QUrl(object.value(QLatin1String("liveloxImportEventUrl")).toString());
		if (event_id.isEmpty() || !import_url.isValid() || import_url.isRelative())
			fail(tr("Unexpected answer from the server."));
		else
			uploadFile(0);
	});
}


void LiveloxClient::uploadFile(std::size_t index)
{
	if (index >= package.files.size())
	{
		validate();
		return;
	}
	auto const& file = package.files[index];
	emit progress(tr("Uploading %1...").arg(file.name));
	auto file_request = request(QLatin1String("/importableEvents/") + event_id + QLatin1String("/files/") + file.name);
	file_request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
	handleReply(network.post(file_request, file.data), [this, index](const QByteArray&) { uploadFile(index + 1); });
}


void LiveloxClient::validate()
{
	emit progress(tr("Checking the event..."));
	handleReply(network.get(request(QLatin1String("/importableEvents/") + event_id + QLatin1String("/validationErrors"))), [this](const QByteArray& data) {
		QStringList errors;
		auto const object = QJsonDocument::fromJson(data).object();
		for (auto const& error : object.value(QLatin1String("errors")).toArray())
			errors.push_back(error.toString());
		if (!errors.isEmpty())
		{
			fail(tr("Livelox can't use the data:") + QLatin1Char('\n') + errors.join(QLatin1Char('\n')));
			return;
		}
		auto const url = import_url;
		stop();
		emit finished(url);
	});
}


}  // namespace OpenOrienteering
