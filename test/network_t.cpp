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

#include <cmath>
#include <memory>
#include <vector>

#include <QtTest>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QSignalSpy>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>

#include "global.h"
#include "test_config.h"

#include "core/georeferencing.h"
#include "core/map.h"
#include "core/courses/course_setting.h"
#include "core/objects/object.h"
#include "core/symbols/area_symbol.h"
#include "core/map_color.h"
#include "fileformats/livelox_client.h"
#include "gui/map/map_livelox_feature.h"
#include "gui/map/map_share_feature.h"
#include "util/share_server.h"

using namespace OpenOrienteering;


/// Replaces the web service of Livelox
class LiveloxMock : public QTcpServer
{
	Q_OBJECT
public:
	struct Request
	{
		QByteArray method;
		QString path;
		QByteArray header;
		QByteArray body;
	};
	std::vector<Request> requests;
	QByteArray validation_errors = R"({"errors": [], "warnings": ["Not important"]})";
	int event_status = 200;
	
	LiveloxMock()
	{
		connect(this, &QTcpServer::newConnection, this, [this]() {
			auto* socket = nextPendingConnection();
			auto data = std::make_shared<QByteArray>();
			connect(socket, &QTcpSocket::readyRead, this, [this, socket, data]() {
				*data += socket->readAll();
				auto const end = data->indexOf("\r\n\r\n");
				if (end < 0)
					return;
				auto const header = data->left(end);
				auto const pos = header.toLower().indexOf("content-length:");
				auto const size = pos < 0 ? 0 : header.mid(pos + 15, header.indexOf('\r', pos) - pos - 15).trimmed().toInt();
				if (data->size() < end + 4 + size)
					return;
				auto const line = header.left(header.indexOf('\r')).split(' ');
				requests.push_back({ line[0], QString::fromLatin1(line[1]), header, data->mid(end + 4, size) });
				data->clear();
				respond(socket, requests.back());
			});
		});
	}
	
private:
	void respond(QTcpSocket* socket, const Request& request)
	{
		auto status = 404;
		QByteArray body;
		if (request.path == QLatin1String("/oauth2/token"))
		{
			status = 200;
			body = R"({"access_token": "secret", "refresh_token": "r", "expires_in": 86400})";
		}
		else if (!request.header.contains("Authorization: Bearer secret"))
		{
			status = 401;
		}
		else if (request.path == QLatin1String("/importableEvents"))
		{
			status = event_status;
			body = status == 200 ? R"({"id": "abc", "liveloxImportEventUrl": "https://www.example.com/import?id=abc"})" : "Name is missing";
		}
		else if (request.path.startsWith(QLatin1String("/importableEvents/abc/files/")))
		{
			status = 201;
		}
		else if (request.path == QLatin1String("/importableEvents/abc/validationErrors"))
		{
			status = 200;
			body = validation_errors;
		}
		socket->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
		socket->disconnectFromHost();
	}
};


/**
 * @test Tests the exchange with mobile devices, and the upload of courses.
 * 
 * There are only connections inside this computer.
 */
class NetworkTest : public QObject
{
	Q_OBJECT
	
	QNetworkAccessManager network;
	
	struct Response
	{
		int status;
		QByteArray body;
		QByteArray disposition;
	};
	
	Response wait(QNetworkReply* reply)
	{
		QEventLoop loop;
		connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
		QTimer::singleShot(10000, &loop, &QEventLoop::quit);
		loop.exec();
		reply->deleteLater();
		return { reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->readAll(), reply->rawHeader("Content-Disposition") };
	}
	
	Response get(const QUrl& url)
	{
		return wait(network.get(QNetworkRequest(url)));
	}
	
	Response post(const QUrl& url, const QByteArray& name, const QByteArray& data)
	{
		QNetworkRequest request(url);
		request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("multipart/form-data; boundary=----xyz"));
		return wait(network.post(request, "------xyz\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" + name
		                                  + "\"\r\nContent-Type: application/octet-stream\r\n\r\n" + data + "\r\n------xyz--\r\n"));
	}
	
	static void setupMap(Map& map)
	{
		Georeferencing georef;
		georef.setScaleDenominator(10000);
		QVERIFY(georef.setProjectedCRS(QStringLiteral("PROJ.4"), QStringLiteral("+proj=utm +zone=32 +datum=WGS84 +units=m +no_defs")));
		georef.setProjectedRefPoint(QPointF(500000, 5200000));
		map.setGeoreferencing(georef);
		auto* color = new MapColor(QStringLiteral("Green"), 0);
		color->setRgb(MapColorRgb(QColor(Qt::green)));
		color->setCmykFromRgb();
		map.addColor(color, 0);
		auto* symbol = new AreaSymbol();
		symbol->setColor(color);
		map.addSymbol(symbol, 0);
		MapCoordVector coords = { MapCoord(0, 0), MapCoord(50, 0), MapCoord(50, 40), MapCoord(0, 40), MapCoord(0, 0) };
		coords.back().setClosePoint(true);
		map.addObject(new PathObject(symbol, coords));
	}
	
	static void addCourse(Map& map)
	{
		CourseSetting setting;
		for (int i = 0; i < 3; ++i)
		{
			CourseControl control;
			control.type = i == 0 ? CourseControl::Start : CourseControl::Control;
			control.code = QString::number(31 + i);
			control.position = MapCoord(10.0 + 10 * i, 10.0);
			setting.controls.push_back(control);
		}
		Course course;
		course.name = QStringLiteral("A");
		course.sequence = QStringLiteral("31 32 33");
		setting.courses.push_back(course);
		map.setCourseSetting(setting);
	}
	
	static LiveloxEvent testEvent()
	{
		LiveloxEvent event;
		event.name = QStringLiteral("Test <event>");
		event.start = QDateTime(QDate(2027, 5, 1), QTime(8, 0), Qt::UTC);
		event.end = event.start.addSecs(3600);
		event.country = QStringLiteral("che");
		event.level = QStringLiteral("club");
		return event;
	}
	
private slots:
	void initTestCase()
	{
		doStaticInitializations();
		QDir::addSearchPath(QStringLiteral("data"), QDir(QString::fromUtf8(MAPPER_TEST_SOURCE_DIR)).absoluteFilePath(QStringLiteral("..")));
		network.setProxy(QNetworkProxy::NoProxy);
	}
	
	void shareServerTest()
	{
		ShareServer server;
		QVERIFY(server.url().isEmpty());
		QByteArray const data = QByteArray(3000000, 'x') + QByteArray("\0\r\n--", 5);
		server.setFile(QStringLiteral("Wald <1>.omap"), data);
		QVERIFY(server.listen(QHostAddress::LocalHost));
		auto const url = server.url();
		QCOMPARE(url.path().length(), 34);
		
		auto const page = get(url);
		QCOMPARE(page.status, 200);
		QVERIFY(page.body.contains("Wald _1_.omap"));
		
		QSignalSpy downloaded(&server, &ShareServer::downloaded);
		auto const file = get(url.resolved(QUrl(QStringLiteral("map"))));
		QCOMPARE(file.status, 200);
		QVERIFY(file.body == data);
		QVERIFY(file.disposition.contains("Wald%20_1_.omap"));
		QCOMPARE(downloaded.count(), 1);
		
		QSignalSpy received(&server, &ShareServer::received);
		auto const upload_url = url.resolved(QUrl(QStringLiteral("upload")));
		QCOMPARE(post(upload_url, "..\\..\\/etc/W\xc3\xa4ld.omap", data).status, 200);
		QCOMPARE(received.count(), 1);
		QCOMPARE(received[0][0].toString(), QString::fromUtf8("W\xc3\xa4ld.omap"));
		QVERIFY(received[0][1].toByteArray() == data);
		QCOMPARE(post(upload_url, "", "").status, 400);
		QCOMPARE(received.count(), 1);
		
		// The token is required.
		auto wrong = url;
		wrong.setPath(QStringLiteral("/"));
		QCOMPARE(get(wrong).status, 404);
		wrong.setPath(QStringLiteral("/00000000000000000000000000000000/map"));
		QCOMPARE(get(wrong).status, 404);
		QCOMPARE(get(url.resolved(QUrl(QStringLiteral("other")))).status, 404);
		
		// The address changes after a restart.
		QVERIFY(server.listen(QHostAddress::LocalHost));
		QVERIFY(server.url().path() != url.path());
		server.close();
		QVERIFY(server.url().isEmpty());
	}
	
	void invalidRequestsTest_data()
	{
		QTest::addColumn<QByteArray>("request");
		QTest::addColumn<QByteArray>("status");
		QTest::newRow("garbage")       << QByteArray("abc\r\n\r\n") << QByteArray("400");
		QTest::newRow("long header")   << QByteArray(20000, 'x') << QByteArray("431");
		QTest::newRow("large upload")  << QByteArray("POST TOKENupload HTTP/1.1\r\nContent-Length: 999999999999\r\n\r\n") << QByteArray("413");
		QTest::newRow("invalid size")  << QByteArray("POST TOKENupload HTTP/1.1\r\nContent-Length: -5\r\n\r\n") << QByteArray("400");
		QTest::newRow("chunked")       << QByteArray("POST TOKENupload HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n") << QByteArray("400");
		QTest::newRow("no boundary")   << QByteArray("POST TOKENupload HTTP/1.1\r\nContent-Length: 3\r\n\r\nabc") << QByteArray("400");
		QTest::newRow("no token")      << QByteArray("POST /upload HTTP/1.1\r\nContent-Length: 1000000\r\n\r\n") << QByteArray("404");
	}
	
	void invalidRequestsTest()
	{
		QFETCH(QByteArray, request);
		QFETCH(QByteArray, status);
		ShareServer server;
		QVERIFY(server.listen(QHostAddress::LocalHost));
		QTcpSocket socket;
		socket.connectToHost(QHostAddress::LocalHost, quint16(server.url().port()));
		QTRY_COMPARE(socket.state(), QAbstractSocket::ConnectedState);
		socket.write(request.replace("TOKEN", server.url().path().toLatin1()));
		QTRY_COMPARE(socket.state(), QAbstractSocket::UnconnectedState);
		QCOMPARE(socket.readAll().mid(9, 3), status);
	}
	
	void versionsTest()
	{
		QTemporaryDir dir;
		auto const path = MapShareFeature::storeVersion(dir.path(), QStringLiteral("Wald"), "abc");
		QVERIFY(QFileInfo::exists(path));
		auto const name = QFileInfo(path).fileName();
		QCOMPARE(MapShareFeature::findVersion(dir.path(), name), path);
		// Browsers and users change names.
		auto base = QFileInfo(path).completeBaseName();
		QCOMPARE(MapShareFeature::findVersion(dir.path(), base + QStringLiteral(" (1).omap")), path);
		QCOMPARE(MapShareFeature::findVersion(dir.path(), QStringLiteral("20270101-120000_") + base + QStringLiteral("_2.xmap")), path);
		QVERIFY(MapShareFeature::findVersion(dir.path(), QStringLiteral("Wald.omap")).isEmpty());
		QVERIFY(MapShareFeature::findVersion(dir.path(), QStringLiteral("Wald_v0123456789.omap")).isEmpty());
		
		// No accumulation of IDs
		auto const second = MapShareFeature::storeVersion(dir.path(), base, "abcd");
		QCOMPARE(QFileInfo(second).fileName().count(QLatin1String("_v")), 1);
		QVERIFY(second != path);
		
		auto const first_received = MapShareFeature::storeReceived(dir.path(), name, "1");
		auto const second_received = MapShareFeature::storeReceived(dir.path(), name, "2");
		QVERIFY(QFileInfo::exists(first_received));
		QVERIFY(QFileInfo::exists(second_received));
		QVERIFY(first_received != second_received);
		QCOMPARE(MapShareFeature::findVersion(dir.path(), QFileInfo(second_received).fileName()), path);
		
		QVERIFY(!MapShareFeature::qrCode("http://192.168.100.100:65535/0123456789abcdef0123456789abcdef/", 5).isNull());
	}
	
	void liveloxPackageTest()
	{
		Map map;
		setupMap(map);
		QString error;
		QVERIFY(LiveloxClient::createPackage(map, testEvent(), &error).files.empty());
		QVERIFY(!error.isEmpty());  // No courses
		
		addCourse(map);
		auto const view = map.courseView();
		error.clear();
		auto const package = LiveloxClient::createPackage(map, testEvent(), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(map.courseView().visible, view.visible);
		QCOMPARE(int(package.files.size()), 2);
		
		auto const image = QImage::fromData(package.files[0].data);
		QCOMPARE(image.size(), QSize(624, 504));  // 1 mm margin
		QCOMPARE(image.pixelColor(300, 250), QColor(Qt::green));
		QCOMPARE(image.pixelColor(2, 2), QColor(Qt::white));
		// There are no courses in the image.
		for (int x = 100; x < 500; ++x)
			QCOMPARE(image.pixelColor(x, 132), QColor(Qt::green));
		
		auto const& event = package.event;
		QCOMPARE(event[QLatin1String("timeInterval")].toObject()[QLatin1String("start")].toString(), QStringLiteral("2027-05-01T08:00:00Z"));
		QCOMPARE(event[QLatin1String("country")].toString(), QStringLiteral("CHE"));
		QVERIFY(!event.contains(QLatin1String("organisers")));
		auto const json_map = event[QLatin1String("maps")].toArray()[0].toObject();
		QCOMPARE(json_map[QLatin1String("mapScale")].toInt(), 10000);
		auto const mapping = json_map[QLatin1String("georeference")].toObject()[QLatin1String("coordinateMapping")].toObject();
		auto const positions = mapping[QLatin1String("positions")].toArray();
		auto const image_positions = mapping[QLatin1String("imagePositions")].toArray();
		QCOMPARE(positions.size(), 4);
		QCOMPARE(image_positions.size(), 4);
		QCOMPARE(image_positions[2].toObject()[QLatin1String("x")].toInt(), 624);
		QCOMPARE(image_positions[2].toObject()[QLatin1String("y")].toInt(), 504);
		auto const expected = map.getGeoreferencing().toGeographicCoords(MapCoordF(51, 41));
		QVERIFY(std::abs(positions[2].toObject()[QLatin1String("latitude")].toDouble() - expected.latitude()) < 1e-8);
		QVERIFY(std::abs(positions[2].toObject()[QLatin1String("longitude")].toDouble() - expected.longitude()) < 1e-8);
		
		QTemporaryDir dir;
		QVERIFY(MapLiveloxFeature::saveFiles(package, dir.path(), &error));
		QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("map.png"))));
		QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("courses.xml"))));
		QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("map.pgw"))));
		auto const world_file = package.world_file.split('\n');
		// 12 pixels per mm, i.e. 0.83 m on the ground, and slightly less in UTM coordinates
		QVERIFY(std::abs(world_file[0].trimmed().toDouble() - 10.0 / 12) < 0.0005);
		QVERIFY(std::abs(world_file[1].trimmed().toDouble()) < 0.0001);
		QVERIFY(std::abs(world_file[3].trimmed().toDouble() + 10.0 / 12) < 0.0005);
		QVERIFY(std::abs(world_file[4].trimmed().toDouble() - (500000 - 10 + 5.0 / 12)) < 0.01);
		QVERIFY(std::abs(world_file[5].trimmed().toDouble() - (5200000 + 10 - 5.0 / 12)) < 0.01);
	}
	
	void liveloxUploadTest()
	{
		LiveloxMock mock;
		QVERIFY(mock.listen(QHostAddress::LocalHost));
		quint16 free_port;
		{
			QTcpServer server;
			QVERIFY(server.listen(QHostAddress::LocalHost));
			free_port = server.serverPort();
		}
		
		LiveloxPackage package;
		package.event.insert(QStringLiteral("name"), QStringLiteral("Test"));
		package.files = { { QStringLiteral("map.png"), QByteArray(100000, 'm') }, { QStringLiteral("courses.xml"), "<xml/>" } };
		
		LiveloxClient client;
		client.setServiceUrl(QUrl(QString::fromLatin1("http://127.0.0.1:%1").arg(mock.serverPort())));
		client.setClientId(QStringLiteral("my client&id"));
		client.setPort(free_port);
		QSignalSpy login(&client, &LiveloxClient::loginRequired);
		QSignalSpy finished(&client, &LiveloxClient::finished);
		QSignalSpy failed(&client, &LiveloxClient::failed);
		
		client.upload(package);
		QCOMPARE(login.count(), 1);
		auto const query = QUrlQuery(login[0][0].toUrl());
		QCOMPARE(query.queryItemValue(QStringLiteral("client_id"), QUrl::FullyDecoded), QStringLiteral("my client&id"));
		QCOMPARE(query.queryItemValue(QStringLiteral("redirect_uri"), QUrl::FullyDecoded), LiveloxClient::redirectUri(free_port));
		auto const state = query.queryItemValue(QStringLiteral("state"));
		QVERIFY(state.length() > 30);
		
		// Requests with a wrong state are ignored.
		auto const redirect = LiveloxClient::redirectUri(free_port);
		QCOMPARE(get(QUrl(redirect + QStringLiteral("?code=evil&state=wrong"))).status, 400);
		QVERIFY(mock.requests.empty());
		QCOMPARE(get(QUrl(redirect + QStringLiteral("?code=a%2Bb&state=") + state)).status, 200);
		QTRY_COMPARE(finished.count(), 1);
		QCOMPARE(failed.count(), 0);
		QCOMPARE(finished[0][0].toUrl().toString(), QStringLiteral("https://www.example.com/import?id=abc"));
		
		QCOMPARE(int(mock.requests.size()), 5);
		auto const token_query = QUrlQuery(QString::fromLatin1(mock.requests[0].body));
		QCOMPARE(token_query.queryItemValue(QStringLiteral("code"), QUrl::FullyDecoded), QStringLiteral("a+b"));
		auto const verifier = token_query.queryItemValue(QStringLiteral("code_verifier")).toLatin1();
		QCOMPARE(QCryptographicHash::hash(verifier, QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals),
		         query.queryItemValue(QStringLiteral("code_challenge")).toLatin1());
		QCOMPARE(QJsonDocument::fromJson(mock.requests[1].body).object(), package.event);
		QCOMPARE(mock.requests[2].path, QStringLiteral("/importableEvents/abc/files/map.png"));
		QVERIFY(mock.requests[2].body == package.files[0].data);
		QCOMPARE(mock.requests[3].path, QStringLiteral("/importableEvents/abc/files/courses.xml"));
		
		// No new login. Errors are reported.
		mock.validation_errors = R"({"errors": ["Too few controls"]})";
		client.upload(package);
		QTRY_COMPARE(failed.count(), 1);
		QVERIFY(failed[0][0].toString().contains(QLatin1String("Too few controls")));
		mock.event_status = 400;
		client.upload(package);
		QTRY_COMPARE(failed.count(), 2);
		QVERIFY(failed[1][0].toString().contains(QLatin1String("Name is missing")));
		QCOMPARE(login.count(), 1);
		QCOMPARE(finished.count(), 1);
		QVERIFY(!client.isActive());
		
		// Login refused by the user
		client.setClientId(QStringLiteral("other"));
		client.upload(package);
		QCOMPARE(login.count(), 2);
		auto const new_state = QUrlQuery(login[1][0].toUrl()).queryItemValue(QStringLiteral("state"));
		QVERIFY(new_state != state);
		get(QUrl(redirect + QStringLiteral("?error=access_denied&state=") + new_state));
		QTRY_COMPARE(failed.count(), 3);
		QVERIFY(failed[2][0].toString().contains(QLatin1String("access_denied")));
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "offscreen");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(NetworkTest)
#include "network_t.moc"
