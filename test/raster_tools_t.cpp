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

#include <cpl_conv.h>
#include <gdal.h>
#include <ogr_srs_api.h>

#include <QtTest>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QObject>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QTemporaryDir>
#include <QTransform>

#include "core/georeferencing.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/map_view.h"
#include "core/objects/object.h"
#include "core/symbols/line_symbol.h"
#include "gdal/gdal_image_reader.h"
#include "gdal/gdal_manager.h"
#include "gdal/raster_feature.h"
#include "gdal/raster_tools.h"
#include "templates/template.h"

using namespace OpenOrienteering;


/**
 * @test Tests contour lines, terrain images, and sections of online maps.
 */
class RasterToolsTest : public QObject
{
	Q_OBJECT
	
	QTemporaryDir dir;
	QString const crs = QStringLiteral("+proj=utm +zone=32 +datum=WGS84 +units=m +no_defs");
	
	static constexpr double left = 500000;
	static constexpr double top  = 5200000;
	
	QString path(const char* name) const { return QDir(dir.path()).filePath(QString::fromLatin1(name)); }
	
	/// Creates a raster file with 1 m pixels.
	template <class Function>
	QString createRaster(const char* name, int size, int bands, GDALDataType type, const QByteArray& crs_spec, Function value)
	{
		auto const filename = path(name);
		auto* dataset = GDALCreate(GDALGetDriverByName("GTiff"), filename.toUtf8(), size, size, bands, type, nullptr);
		double transform[6] = { left, 1, 0, top, 0, -1 };
		GDALSetGeoTransform(dataset, transform);
		if (!crs_spec.isEmpty())
		{
			auto* srs = OSRNewSpatialReference(nullptr);
			OSRSetFromUserInput(srs, crs_spec);
			char* wkt = nullptr;
			OSRExportToWkt(srs, &wkt);
			GDALSetProjection(dataset, wkt);
			CPLFree(wkt);
			OSRDestroySpatialReference(srs);
		}
		std::vector<float> line(static_cast<std::size_t>(size));
		for (int band = 1; band <= bands; ++band)
		{
			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
					line[std::size_t(x)] = float(value(x, y, band));
				if (GDALRasterIO(GDALGetRasterBand(dataset, band), GF_Write, 0, y, size, 1, line.data(), size, 1, GDT_Float32, 0, 0) != CE_None)
					qFatal("Cannot write test data");
			}
		}
		GDALClose(dataset);
		return filename;
	}
	
	/// A cone with a height of 50 m and a slope of 45 degrees
	QString createCone(const QByteArray& crs_spec)
	{
		return createRaster("cone.tif", 200, 1, GDT_Float32, crs_spec, [](int x, int y, int) {
			return qMax(0.0, 50.2 - std::hypot(x + 0.5 - 100, y + 0.5 - 100));
		});
	}
	
	void setupGeoreferencing(Map& map)
	{
		Georeferencing georef;
		georef.setScaleDenominator(10000);
		QVERIFY(georef.setProjectedCRS(QStringLiteral("PROJ.4"), crs));
		georef.setProjectedRefPoint(QPointF(left + 100, top - 100));
		QCOMPARE(georef.getState(), Georeferencing::Geospatial);
		map.setGeoreferencing(georef);
	}
	
private slots:
	void initTestCase()
	{
		QVERIFY(dir.isValid());
		GdalManager();
	}
	
	void contoursTest_data()
	{
		QTest::addColumn<QByteArray>("crs_spec");
		QTest::newRow("same CRS") << crs.toLatin1();
		QTest::newRow("no CRS")   << QByteArray();
	}
	
	void contoursTest()
	{
		QFETCH(QByteArray, crs_spec);
		auto const dem = createCone(crs_spec);
		
		Map map;
		setupGeoreferencing(map);
		auto* contour_symbol = new LineSymbol();
		map.addSymbol(contour_symbol, 0);
		auto* index_symbol = new LineSymbol();
		map.addSymbol(index_symbol, 1);
		
		RasterTools::ContourOptions options;
		options.interval = 10;
		options.index_every = 2;
		options.smoothing = 0;
		options.symbol = contour_symbol;
		options.index_symbol = index_symbol;
		QString error;
		auto const contours = RasterTools::createContours(dem, map.getGeoreferencing(), options, {}, &error);
		
		auto count = 0;
		for (auto const& contour : contours)
		{
			auto const elevation = contour->getTag(QStringLiteral("ele")).toDouble();
			if (elevation <= 0)
				continue;  // the border of the plain
			++count;
			contour->update();
			QCOMPARE(int(contour->parts().size()), 1);
			QVERIFY(contour->parts().front().isClosed());
			QVERIFY(contour->getSymbol() == (qRound(elevation) % 20 == 0 ? index_symbol : contour_symbol));
			// 1 m is 0.1 mm on the map. The center is at (0,0).
			auto const radius = 0.1 * (50.2 - elevation);
			auto const extent = contour->getExtent();
			QVERIFY(qAbs(extent.center().x()) < 0.1);
			QVERIFY(qAbs(extent.center().y()) < 0.1);
			for (auto const& path_coord : contour->parts().front().path_coords)
				QVERIFY2(qAbs(path_coord.pos.length() - radius) < 0.15, QByteArray::number(path_coord.pos.length() - radius));
		}
		QCOMPARE(count, 4 + (options.min_length < 0.1 ? 1 : 0));  // 10, 20, 30, 40 m; 50 m is too short
	}
	
	void contourErrorsTest()
	{
		LineSymbol symbol;
		RasterTools::ContourOptions options;
		options.symbol = &symbol;
		QString error;
		Map map;
		QVERIFY(RasterTools::createContours(path("cone.tif"), map.getGeoreferencing(), options, {}, &error).empty());
		QVERIFY(!error.isEmpty());  // not georeferenced
		
		setupGeoreferencing(map);
		error.clear();
		QVERIFY(RasterTools::createContours(path("missing.tif"), map.getGeoreferencing(), options, {}, &error).empty());
		QVERIFY(!error.isEmpty());
		
		error.clear();
		auto const cancel = [](double) { return false; };
		QVERIFY(RasterTools::createContours(createCone(crs.toLatin1()), map.getGeoreferencing(), options, cancel, &error).empty());
	}
	
	void noDataTest()
	{
		// There must not be contour lines along the border of missing data.
		auto const dem = createRaster("nodata.tif", 100, 1, GDT_Float32, crs.toLatin1(), [](int x, int, int) {
			return x < 50 ? std::nan("") : 23.0;
		});
		Map map;
		setupGeoreferencing(map);
		LineSymbol symbol;
		RasterTools::ContourOptions options;
		options.symbol = &symbol;
		QString error;
		QVERIFY(RasterTools::createContours(dem, map.getGeoreferencing(), options, {}, &error).empty());
	}
	
	void terrainImagesTest()
	{
		auto const dem = createCone(crs.toLatin1());
		QString error;
		QVERIFY2(RasterTools::createHillshade(dem, path("hillshade.tif"), {}, &error), qPrintable(error));
		auto const hillshade = GdalImageReader(path("hillshade.tif")).read();
		QCOMPARE(hillshade.size(), QSize(200, 200));
		// The plain has got a constant value, the cone is lit from the northwest.
		QCOMPARE(hillshade.pixel(5, 5), hillshade.pixel(190, 190));
		QVERIFY(qGray(hillshade.pixel(85, 85)) > qGray(hillshade.pixel(115, 115)));
		
		QVERIFY2(RasterTools::createSlopeImage(dem, path("slope.tif"), 50, {}, &error), qPrintable(error));
		auto const slope = GdalImageReader(path("slope.tif")).read();
		QCOMPARE(slope.size(), QSize(200, 200));
		QCOMPARE(qGray(slope.pixel(5, 5)), 255);
		QVERIFY(qAbs(qGray(slope.pixel(80, 100)) - 25) <= 3);  // 45 of 50 degrees
		
		QVERIFY(!RasterTools::createHillshade(path("missing.tif"), path("failed.tif"), {}, &error));
		QVERIFY(!QFileInfo::exists(path("failed.tif")));
	}
	
	void heightImageTest()
	{
		// Different size of the grids, and trees of 25 m in the right half
		auto const terrain = createRaster("terrain.tif", 200, 1, GDT_Float32, crs.toLatin1(), [](int x, int, int) {
			return 500 + 0.1 * x;
		});
		auto const surface = createRaster("surface.tif", 100, 1, GDT_Float32, crs.toLatin1(), [](int x, int, int) {
			return 500 + 0.1 * x + (x < 50 ? 0 : 25);
		});
		QString error;
		QVERIFY2(RasterTools::createHeightImage(surface, terrain, path("height.tif"), 25, {}, &error), qPrintable(error));
		auto const image = GdalImageReader(path("height.tif")).read();
		QCOMPARE(image.size(), QSize(100, 100));
		QCOMPARE(QColor(image.pixel(20, 50)), QColor(Qt::white));
		QCOMPARE(QColor(image.pixel(70, 50)), QColor(0, 70, 20));
		
		QVERIFY(!RasterTools::createHeightImage(surface, path("missing.tif"), path("failed.tif"), 25, {}, &error));
	}
	
	void rasterSectionTest()
	{
		// Left half red, right half blue
		auto const source = createRaster("source.tif", 100, 3, GDT_Byte, crs.toLatin1(), [](int x, int, int band) {
			return (x < 50) == (band == 1) && band != 2 ? 255 : 0;
		});
		QString error;
		auto const extent = QRectF(QPointF(left + 30, top - 60), QPointF(left + 70, top - 30));
		QVERIFY2(RasterTools::saveRasterSection(source, path("section.tif"), extent, crs, 0.5, {}, &error), qPrintable(error));
		
		GdalImageReader reader(path("section.tif"));
		auto const image = reader.read();
		QCOMPARE(image.size(), QSize(80, 60));
		QCOMPARE(QColor(image.pixel(10, 30)), QColor(Qt::red));
		QCOMPARE(QColor(image.pixel(70, 30)), QColor(Qt::blue));
		auto const georef = reader.readGeoTransform();
		QCOMPARE(georef.transform.pixel_to_world.map(QPointF(0, 0)), QPointF(left + 30, top - 30));
		
		// The result can be opened as a georeferenced template.
		Map map;
		setupGeoreferencing(map);
		MapView view(&map);
		auto temp = Template::templateForPath(path("section.tif"), &map);
		QVERIFY(bool(temp));
		
		// Too large
		error.clear();
		QVERIFY(!RasterTools::saveRasterSection(source, path("large.tif"), extent, crs, 0.0001, {}, &error));
		QVERIFY(!error.isEmpty());
		QVERIFY(!QFileInfo::exists(path("large.tif")));
	}
	
	void sourcesTest()
	{
		auto const tiles = RasterTools::tileSource(QStringLiteral("https://example.org/{z}/{x}/{y}.png?a=1&b=2"), 17);
		QVERIFY(tiles.contains(QLatin1String("https://example.org/${z}/${x}/${y}.png?a=1&amp;b=2")));
		QVERIFY(tiles.contains(QLatin1String("<TileLevel>17</TileLevel>")));
		
		auto const wms = RasterTools::wmsSource(QStringLiteral("https://example.org/wms"), QStringLiteral("a,b"), QStringLiteral("image/png"));
		QVERIFY(wms.contains(QLatin1String("https://example.org/wms?")));
		QVERIFY(wms.contains(QLatin1String("<Layers>a,b</Layers>")));
		
		// GDAL accepts the definitions. This doesn't access the network.
		if (GDALGetDriverByName("WMS"))
		{
			for (auto const& source : { tiles, wms })
			{
				auto* dataset = GDALOpen(source.toUtf8(), GA_ReadOnly);
				QVERIFY(dataset);
				QCOMPARE(GDALGetRasterCount(dataset), 3);
				GDALClose(dataset);
			}
		}
	}
	
	void georeferencedPdfTest()
	{
		if (!GDALGetDriverByName("PDF"))
			QSKIP("GDAL is built without PDF support");
		
		auto const filename = path("map.pdf");
		{
			QPdfWriter writer(filename);
			writer.setPageSize(QPageSize(QPageSize::A4));
			QPainter painter(&writer);
			painter.drawRect(100, 100, 500, 500);
		}
		Map map;
		setupGeoreferencing(map);
		// The map's origin is 10 mm right and 20 mm below the corner of the paper.
		auto const paper_to_map = QTransform::fromTranslate(-10, -20);
		QString error;
		QVERIFY2(RasterTools::georeferencePdf(filename, QSizeF(210, 297), paper_to_map, map.getGeoreferencing(), &error), qPrintable(error));
		
		auto* dataset = GDALOpen(filename.toUtf8(), GA_ReadOnly);
		QVERIFY(dataset);
		double transform[6];
		QCOMPARE(GDALGetGeoTransform(dataset, transform), CE_None);
		QVERIFY(qstrlen(GDALGetProjectionRef(dataset)) > 0);
		auto const width = GDALGetRasterXSize(dataset);
		GDALClose(dataset);
		auto const& georef = map.getGeoreferencing();
		auto const top_left = georef.toProjectedCoords(MapCoordF(-10, -20));
		auto const top_right = georef.toProjectedCoords(MapCoordF(200, -20));
		QVERIFY(qAbs(transform[0] - top_left.x()) < 1);
		QVERIFY(qAbs(transform[3] - top_left.y()) < 1);
		QVERIFY(qAbs(transform[0] + width * transform[1] - top_right.x()) < 1);
		
		Map local_map;
		QVERIFY(!RasterTools::georeferencePdf(filename, QSizeF(210, 297), paper_to_map, local_map.getGeoreferencing(), &error));
	}
	
	void projectedExtentTest()
	{
		Map map;
		setupGeoreferencing(map);
		auto const extent = RasterFeature::projectedExtent(map.getGeoreferencing(), QRectF(-10, -5, 20, 10));
		// Scale factors differ slightly from 1.
		QVERIFY(qAbs(extent.width() - 200) < 1);
		QVERIFY(qAbs(extent.height() - 100) < 1);
		QVERIFY(qAbs(extent.center().x() - (left + 100)) < 1);
		QVERIFY(qAbs(extent.center().y() - (top - 100)) < 1);
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "minimal");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(RasterToolsTest)
#include "raster_tools_t.moc"
