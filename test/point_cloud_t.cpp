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

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include <cpl_vsi.h>

#include <QtEndian>
#include <QtTest>
#include <QByteArray>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QObject>
#include <QString>
#include <QTemporaryDir>

#include "global.h"
#include "test_config.h"
#include "gdal/gdal_manager.h"
#include "gdal/point_cloud.h"

#include <gdal.h>

using namespace OpenOrienteering;

namespace {
	constexpr double origin_x = 2688000;
	constexpr double origin_y = 1209000;
}


/**
 * @test Tests reading LAS files, and the images which are created from them.
 */
class PointCloudTest : public QObject
{
	Q_OBJECT
	
	QTemporaryDir dir;
	
	QString path(const char* name) const { return QDir(dir.path()).filePath(QString::fromLatin1(name)); }
	
	template <class T>
	static void set(QByteArray& data, int offset, T value)
	{
		qToLittleEndian(value, data.data() + offset);
	}
	
	static void setDouble(QByteArray& data, int offset, double value)
	{
		quint64 bits;
		std::memcpy(&bits, &value, sizeof bits);
		set(data, offset, bits);
	}
	
	/// Creates a LAS file. The version is 1.2 for format 1, and 1.4 for format 6.
	QString createLas(const char* name, const std::vector<PointCloud::Point>& points, int format, const QByteArray& crs, quint32 num_missing = 0)
	{
		auto const extended = format >= 6;
		auto const header_size = extended ? 375 : 227;
		auto const record_length = extended ? 30 : 28;
		QByteArray data(header_size, 0);
		data.replace(0, 4, "LASF");
		data[24] = 1;
		data[25] = extended ? 4 : 2;
		set<quint16>(data, 94, quint16(header_size));
		data[104] = char(format);
		set<quint16>(data, 105, quint16(record_length));
		if (extended)
			set<quint64>(data, 247, points.size() + num_missing);
		else
			set<quint32>(data, 107, quint32(points.size()) + num_missing);
		double min[3] = { 1e9, 1e9, 1e9 };
		double max[3] = { -1e9, -1e9, -1e9 };
		for (auto const& point : points)
		{
			double const values[3] = { point.x, point.y, point.z };
			for (int i = 0; i < 3; ++i)
			{
				min[i] = std::min(min[i], values[i]);
				max[i] = std::max(max[i], values[i]);
			}
		}
		double const offsets[3] = { origin_x, origin_y, 0 };
		for (int i = 0; i < 3; ++i)
		{
			setDouble(data, 131 + 8 * i, 0.01);
			setDouble(data, 155 + 8 * i, offsets[i]);
			setDouble(data, 179 + 16 * i, max[i]);
			setDouble(data, 187 + 16 * i, min[i]);
		}
		
		if (!crs.isEmpty())
		{
			// An EPSG code as GeoTIFF key, or WKT
			QByteArray content;
			quint16 id = 2112;
			if (crs.startsWith("EPSG:"))
			{
				id = 34735;
				content.fill(0, 16);
				set<quint16>(content, 0, 1);
				set<quint16>(content, 6, 1);
				set<quint16>(content, 8, 3072);
				set<quint16>(content, 12, 1);
				set<quint16>(content, 14, quint16(crs.mid(5).toInt()));
			}
			else
			{
				content = crs + '\0';
			}
			QByteArray record(54, 0);
			record.replace(2, 15, "LASF_Projection");
			set<quint16>(record, 18, id);
			set<quint16>(record, 20, quint16(content.size()));
			data += record + content;
			set<quint32>(data, 100, 1);
		}
		set<quint32>(data, 96, quint32(data.size()));
		
		for (auto const& point : points)
		{
			QByteArray record(record_length, 0);
			set<qint32>(record, 0, qRound((point.x - origin_x) * 100));
			set<qint32>(record, 4, qRound((point.y - origin_y) * 100));
			set<qint32>(record, 8, qRound(point.z * 100));
			record[extended ? 16 : 15] = char(point.classification);
			data += record;
		}
		QFile file(path(name));
		if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
			qFatal("Cannot write test data");
		return file.fileName();
	}
	
	/**
	 * A slope of 10 % with a cliff, dense and light forest, open land, a house, and a lake.
	 * 
	 * Each zone has got a width of 20 m.
	 */
	static std::vector<PointCloud::Point> makeLandscape()
	{
		std::vector<PointCloud::Point> points;
		for (int i = 0; i < 240; ++i)
		{
			for (int k = 0; k < 120; ++k)
			{
				auto const x = 0.25 + 0.5 * i;
				auto const y = 0.25 + 0.5 * k;
				// 5 m on a horizontal distance of 2 m
				auto const ground = 500 + 0.1 * y + 5 * qBound(0.0, (y - 40) / 2, 1.0);
				auto const zone = i / 40;
				auto const add = [&](double height, int classification) {
					points.push_back({ origin_x + x, origin_y + y, ground + height, quint8(classification) });
				};
				switch (zone)
				{
				case 0:  // open land
					add(0, 2);
					break;
				case 1:  // forest without undergrowth
					add(0, 2);
					add(20, 5);
					break;
				case 2:  // dense undergrowth
					if ((i + k) % 4 == 0)
						add(0, 2);
					add(1.5, 3);
					add(15, 5);
					break;
				case 3:  // house, without ground
					add(8, 6);
					break;
				case 4:  // lake
					add(0, 9);
					if (k % 10 == 0)
						add(0, 2);
					break;
				default:
					add(0, 2);
					if (i % 7 == 0)
						add(100, 18);  // noise
				}
			}
		}
		return points;
	}
	
	/// Returns the pixel at the position in the landscape
	static QColor color(const QImage& image, double x, double y)
	{
		return image.pixelColor(int(x), int(image.height() - y));
	}
	
private slots:
	void initTestCase()
	{
		QVERIFY(dir.isValid());
		doStaticInitializations();
		GdalManager();
	}
	
	void readerTest_data()
	{
		QTest::addColumn<int>("format");
		QTest::addColumn<QByteArray>("crs");
		QTest::newRow("LAS 1.2")       << 1 << QByteArray();
		QTest::newRow("LAS 1.2, EPSG") << 1 << QByteArray("EPSG:2056");
		QTest::newRow("LAS 1.4, WKT")  << 6 << QByteArray("LOCAL_CS[\"Test\"]");
	}
	
	void readerTest()
	{
		QFETCH(int, format);
		QFETCH(QByteArray, crs);
		auto const file = createLas("reader.las", { { origin_x + 1, origin_y + 2, 300.25, 2 }, { origin_x + 11, origin_y + 22, 310, 18 } }, format, crs);
		QString error;
		PointCloud::Reader reader;
		QVERIFY2(reader.open(file, &error), qPrintable(error));
		QCOMPARE(reader.numPoints(), quint64(2));
		QCOMPARE(reader.crs(), crs);
		QCOMPARE(reader.extent(), QRectF(origin_x + 1, origin_y + 2, 10, 20));
		PointCloud::Point point;
		QVERIFY(reader.read(point));
		QCOMPARE(point.x, origin_x + 1);
		QCOMPARE(point.y, origin_y + 2);
		QCOMPARE(point.z, 300.25);
		QCOMPARE(int(point.classification), 2);
		QVERIFY(reader.read(point));
		QCOMPARE(int(point.classification), 18);
		QVERIFY(!reader.read(point));
		QVERIFY(!reader.hasError());
	}
	
	void errorsTest()
	{
		QString error;
		PointCloud::Reader reader;
		QVERIFY(!reader.open(path("missing.las"), &error));
		QVERIFY(!error.isEmpty());
		
		QFile file(path("invalid.las"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(QByteArray(1000, 'x'));
		file.close();
		error.clear();
		QVERIFY(!reader.open(file.fileName(), &error));
		QVERIFY(!error.isEmpty());
		
		PointCloud::Output output;
		output.terrain_path = path("error.tif");
		auto points = makeLandscape();
		QVERIFY(!PointCloud::process({ createLas("incomplete.las", points, 1, {}, 5) }, {}, output, {}, &error));
		QVERIFY(error.contains(QLatin1String("incomplete")));
		
		// Cancel
		QVERIFY(!PointCloud::process({ createLas("cancel.las", std::vector<PointCloud::Point>(300000, points.front()), 1, {}) }, {}, output, [](double) { return false; }, &error));
		
		for (auto& point : points)
			point.classification = 1;
		QVERIFY(!PointCloud::process({ createLas("unclassified.las", points, 1, {}) }, {}, output, {}, &error));
		QVERIFY(error.contains(QLatin1String("classified")));
		QVERIFY(!QFile::exists(output.terrain_path));
	}
	
	void processTest_data()
	{
		QTest::addColumn<bool>("two_files");
		QTest::newRow("one file")  << false;
		QTest::newRow("two files") << true;
	}
	
	void processTest()
	{
		QFETCH(bool, two_files);
		auto const points = makeLandscape();
		QStringList files;
		if (two_files)
		{
			auto const middle = points.begin() + int(points.size() / 2);
			files << createLas("a.las", { points.begin(), middle }, 6, "EPSG:2056")
			      << createLas("b.las", { middle, points.end() }, 6, "EPSG:2056");
		}
		else
		{
			files << createLas("landscape.las", points, 1, "EPSG:2056");
		}
		
		PointCloud::Output output;
		output.terrain_path = path("terrain.tif");
		output.height_path  = path("height.tif");
		output.feature_path = path("features.tif");
		QString error;
		QVERIFY2(PointCloud::process(files, {}, output, {}, &error), qPrintable(error));
		
		// Terrain model, including the gap below the house
		auto* dataset = GDALOpen(output.terrain_path.toUtf8(), GA_ReadOnly);
		QVERIFY(dataset);
		QCOMPARE(GDALGetRasterXSize(dataset), 120);
		QCOMPARE(GDALGetRasterYSize(dataset), 60);
		QVERIFY(QByteArray(GDALGetProjectionRef(dataset)).contains("2056"));
		double transform[6];
		GDALGetGeoTransform(dataset, transform);
		QCOMPARE(transform[0], origin_x);
		QCOMPARE(transform[3], origin_y + 60);
		for (auto x : { 5, 25, 45, 70, 115 })
		{
			float value = 0;
			QCOMPARE(int(GDALRasterIO(GDALGetRasterBand(dataset, 1), GF_Read, x, 60 - 11, 1, 1, &value, 1, 1, GDT_Float32, 0, 0)), int(CE_None));
			auto const tolerance = x == 70 ? 0.5f : 0.15f;  // The house is a gap next to the cliff.
			QVERIFY2(std::abs(value - 501.05f) < tolerance, qPrintable(QString::fromLatin1("%1: %2").arg(x).arg(double(value))));
		}
		GDALClose(dataset);
		
		QImage const features(output.feature_path);
		QCOMPARE(features.size(), QSize(120, 60));
		QCOMPARE(color(features, 10, 10), QColor(PointCloud::FeatureColor::open_land));
		QCOMPARE(color(features, 30, 10), QColor(PointCloud::FeatureColor::forest));
		QCOMPARE(color(features, 50, 10), QColor(PointCloud::FeatureColor::dense[2]));
		QCOMPARE(color(features, 70, 10), QColor(PointCloud::FeatureColor::building));
		QCOMPARE(color(features, 90, 10), QColor(PointCloud::FeatureColor::water));
		QCOMPARE(color(features, 10, 41), QColor(PointCloud::FeatureColor::cliff));
		for (int y = 0; y < 60; ++y)
			QVERIFY(color(features, 70, y) != QColor(PointCloud::FeatureColor::cliff));  // Interpolated below the house
		QCOMPARE(color(features, 10, 50), QColor(PointCloud::FeatureColor::open_land));
		
		QImage const heights(output.height_path);
		QCOMPARE(heights.size(), QSize(120, 60));
		QVERIFY(color(heights, 10, 10).lightness() > 250);
		QVERIFY(color(heights, 30, 10).lightness() < color(heights, 50, 10).lightness());
		QVERIFY(color(heights, 110, 10).lightness() > 250);  // no noise
	}
	
	void archiveTest()
	{
		auto const las = createLas("archived.las", makeLandscape(), 6, "EPSG:2056");
		if (qEnvironmentVariableIsSet("MAPPER_SAVE_LAS"))
			QFile::copy(las, qEnvironmentVariable("MAPPER_SAVE_LAS"));
		auto const archive = path("cloud.las.zip");
		auto* zip = VSIFOpenL((QLatin1String("/vsizip/") + archive + QLatin1String("/tile.las")).toUtf8(), "wb");
		QVERIFY(zip);
		QFile file(las);
		QVERIFY(file.open(QIODevice::ReadOnly));
		auto const data = file.readAll();
		VSIFWriteL(data.constData(), 1, std::size_t(data.size()), zip);
		VSIFCloseL(zip);
		
		auto const files = PointCloud::expandArchives({ archive, las });
		QCOMPARE(files.size(), 2);
		QCOMPARE(files.back(), las);
		PointCloud::Output output;
		output.feature_path = path("archive.tif");
		QString error;
		QVERIFY2(PointCloud::process({ files.front() }, {}, output, {}, &error), qPrintable(error));
		QCOMPARE(color(QImage(output.feature_path), 50, 10), QColor(PointCloud::FeatureColor::dense[2]));
	}
	
	void compressionTest()
	{
		// This file has got the points of createLas() for the landscape, LAS 1.4, format 6.
		auto const file = QDir(QString::fromUtf8(MAPPER_TEST_SOURCE_DIR)).absoluteFilePath(QStringLiteral("data/point-cloud.laz"));
		QString error;
		PointCloud::Reader reader;
		if (!PointCloud::supportsCompression())
		{
			QVERIFY(!reader.open(file, &error));
			QVERIFY(error.contains(QLatin1String("LAZ")));
			QSKIP("Built without LASzip");
		}
		
		QVERIFY2(reader.open(file, &error), qPrintable(error));
		QCOMPARE(reader.crs(), QByteArray("EPSG:2056"));
		auto const points = makeLandscape();
		QCOMPARE(reader.numPoints(), quint64(points.size()));
		PointCloud::Point point;
		for (auto const& expected : points)
		{
			QVERIFY(reader.read(point));
			QVERIFY(std::abs(point.x - expected.x) < 0.006);
			QVERIFY(std::abs(point.y - expected.y) < 0.006);
			QVERIFY(std::abs(point.z - expected.z) < 0.006);
			QCOMPARE(point.classification, expected.classification);
		}
		QVERIFY(!reader.read(point));
		QVERIFY(!reader.hasError());
	}
	
	/// Processes any other file, e.g. MAPPER_POINT_CLOUD=/path/to/file.laz
	void customFileTest()
	{
		auto const file = qEnvironmentVariable("MAPPER_POINT_CLOUD");
		if (file.isEmpty())
			QSKIP("MAPPER_POINT_CLOUD is not set");
		PointCloud::Output output;
		output.terrain_path = file + QLatin1String("-terrain.tif");
		output.height_path  = file + QLatin1String("-height.tif");
		output.feature_path = file + QLatin1String("-features.tif");
		PointCloud::Options options;
		options.default_crs = QStringLiteral("EPSG:2056");
		QString error;
		QElapsedTimer timer;
		timer.start();
		QVERIFY2(PointCloud::process(PointCloud::expandArchives({ file }), options, output, {}, &error), qPrintable(error));
		qDebug("%lld ms", timer.elapsed());
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "offscreen");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(PointCloudTest)
#include "point_cloud_t.moc"
