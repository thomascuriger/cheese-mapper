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

#include <memory>
#include <vector>

#include <gdal.h>

#include <Qt>
#include <QtTest>
#include <QBuffer>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPainter>
#include <QString>
#include <QTemporaryDir>

#include "global.h"
#include "core/georeferencing.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "gdal/gdal_manager.h"
#include "gdal/online_template.h"
#include "templates/template.h"

using namespace OpenOrienteering;

namespace {
	constexpr double origin_x = 500000;
	constexpr double origin_y = 5200000;
}


/**
 * @test Tests background maps which are loaded on demand.
 * 
 * A local file replaces the online service.
 */
class OnlineTemplateTest : public QObject
{
	Q_OBJECT
	
	QTemporaryDir dir;
	QString const crs = QStringLiteral("+proj=utm +zone=32 +datum=WGS84 +units=m +no_defs");
	QString template_path;
	
	/// 1 km x 1 km, with the center at the origin: red (NW), green (NE), blue (SW), yellow (SE)
	QString createImage()
	{
		constexpr auto size = 1000;
		auto const path = QDir(dir.path()).filePath(QStringLiteral("source.tif"));
		auto* dataset = GDALCreate(GDALGetDriverByName("GTiff"), path.toUtf8(), size, size, 3, GDT_Byte, nullptr);
		double transform[6] = { origin_x - 500, 1, 0, origin_y + 500, 0, -1 };
		GDALSetGeoTransform(dataset, transform);
		Georeferencing georef;
		georef.setProjectedCRS(QStringLiteral("PROJ.4"), crs);
		GDALSetProjection(dataset, "PROJCS[\"UTM 32N\",GEOGCS[\"WGS 84\",DATUM[\"WGS_1984\",SPHEROID[\"WGS 84\",6378137,298.257223563]],"
		                           "PRIMEM[\"Greenwich\",0],UNIT[\"degree\",0.0174532925199433]],PROJECTION[\"Transverse_Mercator\"],"
		                           "PARAMETER[\"latitude_of_origin\",0],PARAMETER[\"central_meridian\",9],PARAMETER[\"scale_factor\",0.9996],"
		                           "PARAMETER[\"false_easting\",500000],PARAMETER[\"false_northing\",0],UNIT[\"metre\",1]]");
		std::vector<unsigned char> line(size);
		for (int band = 0; band < 3; ++band)
		{
			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					auto const east = x >= size / 2;
					auto const south = y >= size / 2;
					bool const on[3] = { east == south, east, south && !east };
					line[std::size_t(x)] = on[band] ? 255 : 0;
				}
				if (GDALRasterIO(GDALGetRasterBand(dataset, band + 1), GF_Write, 0, y, size, 1, line.data(), size, 1, GDT_Byte, 0, 0) != CE_None)
					qFatal("Cannot write test data");
			}
		}
		GDALClose(dataset);
		return path;
	}
	
	void setupMap(Map& map, double grivation = 0)
	{
		Georeferencing georef;
		georef.setScaleDenominator(10000);
		QVERIFY(georef.setProjectedCRS(QStringLiteral("PROJ.4"), crs));
		georef.setProjectedRefPoint(QPointF(origin_x, origin_y));
		georef.setDeclination(grivation);
		map.setGeoreferencing(georef);
	}
	
	static std::unique_ptr<Template> loadTemplate(Map& map, const QString& path)
	{
		auto temp = Template::templateForPath(path, &map);
		if (temp && !temp->setupAndLoad(nullptr, nullptr))
			temp.reset();
		return temp;
	}
	
	/// Draws 100 mm x 100 mm with the map's origin in the center.
	static QImage draw(const Template& temp, bool on_screen, int size = 400, const QRectF& clip = { -50, -50, 100, 100 })
	{
		QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::white);
		QPainter painter(&image);
		painter.translate(0.5 * size, 0.5 * size);
		painter.scale(size / 100.0, size / 100.0);
		temp.drawTemplate(&painter, clip, 1, on_screen, 1);
		return image;
	}
	
	/// Returns the pixel at a position in map coordinates.
	static QColor color(const QImage& image, double x, double y)
	{
		return image.pixelColor(int((x + 50) * image.width() / 100), int((y + 50) * image.height() / 100));
	}
	
private slots:
	void initTestCase()
	{
		QVERIFY(dir.isValid());
		doStaticInitializations();
		GdalManager();
		template_path = QDir(dir.path()).filePath(QStringLiteral("test.onlinemap"));
		QVERIFY(OnlineTemplate::saveSource(template_path, createImage()));
	}
	
	void tilesTest()
	{
		QCOMPARE(OnlineTemplate::tileRect({1, -1, 2}), QRectF(-512, 1024, 512, 512));
		auto const tiles = OnlineTemplate::tilesFor(QRectF(-10, 10, 300, 100), 0);
		QCOMPARE(int(tiles.size()), 3);
		QVERIFY(tiles.front() == (OnlineTemplate::TileKey{0, 0, 0}));  // the center
	}
	
	void drawTest_data()
	{
		QTest::addColumn<double>("grivation");
		QTest::newRow("grid north") << 0.0;
		QTest::newRow("rotated")    << 10.0;
	}
	
	void drawTest()
	{
		QFETCH(double, grivation);
		Map map;
		setupMap(map, grivation);
		auto const temp = loadTemplate(map, template_path);
		QVERIFY(bool(temp));
		QCOMPARE(temp->getTemplateType(), "OnlineTemplate");
		QVERIFY(temp->isTemplateGeoreferenced());
		
		// Not on the screen: Complete at once
		for (auto size : { 100, 400, 1500 })
		{
			auto const image = draw(*temp, false, size);
			QCOMPARE(color(image, -20, -20), QColor(Qt::red));
			QCOMPARE(color(image,  20, -20), QColor(Qt::green));
			QCOMPARE(color(image, -20,  20), QColor(Qt::blue));
			QCOMPARE(color(image,  20,  20), QColor(Qt::yellow));
			if (grivation > 0)
			{
				// With a positive declination, grid north is on the left of magnetic north.
				QCOMPARE(color(image, 2, -40), QColor(Qt::green));
				QCOMPARE(color(image, -2, -40), QColor(Qt::green));
				QCOMPARE(color(image, 49, -49), QColor(Qt::white));  // Outside
			}
		}
	}
	
	void backgroundLoadingTest()
	{
		Map map;
		setupMap(map);
		auto const temp = loadTemplate(map, template_path);
		QVERIFY(bool(temp));
		auto const& online = static_cast<OnlineTemplate const&>(*temp);
		QCOMPARE(color(draw(*temp, true), -20, -20), QColor(Qt::white));
		
		// While moving, only a strip is requested. The other tiles must be loaded, too.
		draw(*temp, true, 400, { 45, -50, 5, 100 });
		QTRY_VERIFY_WITH_TIMEOUT(!online.isLoading(), 10000);
		auto const image = draw(*temp, true);
		QCOMPARE(color(image, -20, -20), QColor(Qt::red));
		QCOMPARE(color(image, 48, 20), QColor(Qt::yellow));
		QVERIFY(!online.isLoading());
		
		// After zooming in, there are enlarged tiles at first.
		auto const zoomed = draw(*temp, true, 1600, { 10, 10, 10, 10 });
		QCOMPARE(color(zoomed, 15, 15), QColor(Qt::yellow));
		QVERIFY(online.isLoading());
		QTRY_VERIFY_WITH_TIMEOUT(!online.isLoading(), 10000);
	}
	
	void saveTest()
	{
		QBuffer buffer;
		buffer.open(QIODevice::ReadWrite);
		{
			Map map;
			setupMap(map);
			auto temp = loadTemplate(map, template_path);
			QVERIFY(bool(temp));
			map.addTemplate(-1, std::move(temp));
			QVERIFY(map.exportToIODevice(buffer));
		}
		buffer.seek(0);
		Map map;
		QVERIFY(map.importFromIODevice(buffer));
		QCOMPARE(map.getNumTemplates(), 1);
		auto* temp = map.getTemplate(0);
		QCOMPARE(temp->getTemplateType(), "OnlineTemplate");
		QVERIFY(temp->isTemplateGeoreferenced());
		QVERIFY(temp->tryToFindAndReloadTemplateFile({}));
		QCOMPARE(color(draw(*temp, false), -20, -20), QColor(Qt::red));
		
		std::unique_ptr<Template> copy { temp->duplicate() };
		QCOMPARE(color(draw(*copy, false), 20, 20), QColor(Qt::yellow));
	}
	
	void errorsTest()
	{
		Map map;
		QVERIFY(!loadTemplate(map, template_path));  // Not georeferenced
		
		setupMap(map);
		auto const path = QDir(dir.path()).filePath(QStringLiteral("invalid.onlinemap"));
		QVERIFY(OnlineTemplate::saveSource(path, QStringLiteral("/does/not/exist")));
		auto const temp = loadTemplate(map, path);
		QVERIFY(bool(temp));
		QCOMPARE(color(draw(*temp, false), -20, -20), QColor(Qt::white));
		
		// The user isn't bothered by repeated requests.
		draw(*temp, true);
		QVERIFY(!static_cast<OnlineTemplate const&>(*temp).isLoading());
		
		// Deleting the template while loading
		for (int i = 0; i < 10; ++i)
		{
			auto const other = loadTemplate(map, template_path);
			draw(*other, true, 1000);
		}
		QCoreApplication::processEvents();
	}
	
	/// Loads from the internet, e.g. MAPPER_ONLINE_MAP=/path/to/file.onlinemap
	void customSourceTest()
	{
		auto const path = qEnvironmentVariable("MAPPER_ONLINE_MAP");
		if (path.isEmpty())
			QSKIP("MAPPER_ONLINE_MAP is not set");
		Map map;
		Georeferencing georef;
		georef.setScaleDenominator(10000);
		QVERIFY(georef.setProjectedCRS(QStringLiteral("EPSG"), QStringLiteral("EPSG:2056")));
		georef.setProjectedRefPoint(QPointF(2688300, 1209400));
		map.setGeoreferencing(georef);
		auto const temp = loadTemplate(map, path);
		QVERIFY(bool(temp));
		QElapsedTimer timer;
		timer.start();
		auto const image = draw(*temp, false, 1000);
		qDebug("%lld ms", timer.elapsed());
		QVERIFY(image.save(path + QLatin1String(".png")));
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "offscreen");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(OnlineTemplateTest)
#include "online_template_t.moc"
