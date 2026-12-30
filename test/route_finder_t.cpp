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
#include <cstddef>
#include <limits>
#include <memory>
#include <vector>

#include <QtTest>
#include <QDir>
#include <QObject>
#include <QString>

#include "global.h"
#include "test_config.h"

#include "core/map.h"
#include "core/map_coord.h"
#include "core/courses/course_layer.h"
#include "core/courses/course_setting.h"
#include "core/courses/route_finder.h"
#include "core/objects/object.h"
#include "core/symbols/area_symbol.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/point_symbol.h"
#include "gui/map/map_route_feature.h"

using namespace OpenOrienteering;


/**
 * @test Tests the search for the fastest routes.
 * 
 * The maps have got a scale of 1:10000, i.e. 1 mm is 10 m.
 */
class RouteFinderTest : public QObject
{
	Q_OBJECT
	
	QRectF const extent = { -100, -50, 200, 100 };
	MapCoordF const from = { -50, 0 };
	MapCoordF const to   = { 50, 0 };
	
	/// Larger cells than by default, for speed
	static RouteOptions coarse()
	{
		RouteOptions options;
		options.cell_size = 0.4;
		return options;
	}
	
	static void setupMap(Map& map)
	{
		map.setScaleDenominator(10000);
	}
	
	template <class SymbolType>
	static const Symbol* addSymbol(Map& map, int number)
	{
		auto* symbol = new SymbolType();
		symbol->setNumberComponent(0, number);
		map.addSymbol(symbol, map.getNumSymbols());
		return symbol;
	}
	
	static void addLine(Map& map, int number, const MapCoordVector& coords)
	{
		map.addObject(new PathObject(addSymbol<LineSymbol>(map, number), coords));
	}
	
	static void addArea(Map& map, int number, const QRectF& rect)
	{
		MapCoordVector coords = { MapCoord(rect.topLeft()), MapCoord(rect.topRight()), MapCoord(rect.bottomRight()), MapCoord(rect.bottomLeft()), MapCoord(rect.topLeft()) };
		coords.back().setClosePoint(true);
		map.addObject(new PathObject(addSymbol<AreaSymbol>(map, number), coords));
	}
	
	/// The time for a distance in meters
	static double expectedTime(double distance, double speed)
	{
		return distance * 0.001 * RouteOptions{}.pace / speed;
	}
	
private slots:
	void initTestCase()
	{
		doStaticInitializations();
		QDir::addSearchPath(QStringLiteral("data"), QDir(QString::fromUtf8(MAPPER_TEST_SOURCE_DIR)).absoluteFilePath(QStringLiteral("..")));
	}
	
	void straightTest()
	{
		Map map;
		setupMap(map);
		RouteFinder finder(map, extent, coarse());
		QCOMPARE(finder.speedAt(from), double(RouteFinder::default_speed));
		for (auto const& target : { to, MapCoordF(33, 21), MapCoordF(-60, 40) })
		{
			auto const routes = finder.findRoutes(from, target);
			QVERIFY(!routes.empty());
			auto const& route = routes.front();
			auto const distance = 10 * from.distanceTo(target);
			QVERIFY2(std::abs(route.length - distance) < 0.01 * distance + 3, qPrintable(QString::number(route.length)));
			QVERIFY(std::abs(route.time - expectedTime(distance, RouteFinder::default_speed)) < 0.03 * route.time + 1);
			QCOMPARE(route.climb, 0.0);
			QCOMPARE(route.points.front(), from);
			QCOMPARE(route.points.back(), target);
			QVERIFY(route.points.size() <= 4);
			// No duplicates, in particular no straight ones
			for (std::size_t i = 1; i < routes.size(); ++i)
			{
				auto deviation = 0.0;
				for (auto const& point : routes[i].points)
				{
					auto const direction = (target - from) / from.distanceTo(target);
					auto const offset = point - from;
					deviation = std::max(deviation, std::abs(offset.x() * direction.y() - offset.y() * direction.x()));
				}
				QVERIFY(deviation > 2);
			}
		}
	}
	
	void barrierTest_data()
	{
		QTest::addColumn<int>("symbol");
		QTest::addColumn<bool>("bridge");
		QTest::addColumn<bool>("passable");
		QTest::newRow("impassable cliff")          << 201 << false << false;
		QTest::newRow("impassable fence")          << 518 << false << false;
		QTest::newRow("impassable fence, path")    << 518 << true  << false;
		QTest::newRow("uncrossable river")         << 301 << false << false;
		QTest::newRow("uncrossable river, bridge") << 301 << true  << true;
		QTest::newRow("contour line")              << 101 << false << true;
	}
	
	void barrierTest()
	{
		QFETCH(int, symbol);
		QFETCH(bool, bridge);
		QFETCH(bool, passable);
		Map map;
		setupMap(map);
		// This line is diagonal, in order to detect gaps.
		addLine(map, symbol, { MapCoord(-10.0, -30.0), MapCoord(13.0, 30.0) });
		if (bridge)
			addLine(map, 503, { MapCoord(-20.0, 0.0), MapCoord(20.0, 0.0) });
		RouteFinder finder(map, extent, coarse());
		auto const routes = finder.findRoutes(from, to);
		QVERIFY(!routes.empty());
		if (passable)
			QVERIFY(std::abs(routes.front().length - 1000) < 5);
		else
			QVERIFY2(routes.front().length > 1140, qPrintable(QString::number(routes.front().length)));
		
		// There is no way around a closed barrier.
		Map closed;
		setupMap(closed);
		addLine(closed, symbol, { MapCoord(-5.0, -60.0), MapCoord(8.0, 60.0) });
		QCOMPARE(RouteFinder(closed, extent, coarse()).findRoutes(from, to).empty(), symbol != 101);
	}
	
	void crossingTest()
	{
		Map map;
		setupMap(map);
		addLine(map, 518, { MapCoord(0.0, -60.0), MapCoord(0.0, 60.0) });
		auto* crossing = new PointObject(addSymbol<PointSymbol>(map, 519));
		crossing->setPosition(MapCoordF(0, 20));
		map.addObject(crossing);
		auto const routes = RouteFinder(map, extent, coarse()).findRoutes(from, to);
		QVERIFY(!routes.empty());
		QVERIFY(std::abs(routes.front().length - 2 * std::hypot(500, 200)) < 20);
	}
	
	void roadTest()
	{
		Map map;
		setupMap(map);
		// Dense vegetation, with a road around it
		addArea(map, 410, { -40, -40, 80, 60 });
		addLine(map, 503, { MapCoord(-50.0, 0.0), MapCoord(-45.0, 25.0), MapCoord(45.0, 25.0), MapCoord(50.0, 0.0) });
		RouteFinder finder(map, extent, coarse());
		QCOMPARE(finder.speedAt({0, 0}), 0.12);
		QCOMPARE(finder.speedAt({0, 25}), 1.0);
		auto const routes = finder.findRoutes(from, to);
		QVERIFY(!routes.empty());
		auto const on_road = std::any_of(routes.front().points.begin(), routes.front().points.end(), [](const MapCoordF& p) { return p.y() > 20; });
		QVERIFY(on_road);
		QVERIFY(routes.front().time < finder.evaluate({from, to}).time);
	}
	
	void alternativesTest()
	{
		Map map;
		setupMap(map);
		// A lake with the way on both sides, but not of the same length
		addArea(map, 301, { -30, -20, 60, 45 });
		auto options = coarse();
		options.max_ratio = 1.6;
		auto const routes = RouteFinder(map, extent, options).findRoutes(from, to);
		QVERIFY(routes.size() >= 2);
		QVERIFY(routes[0].time <= routes[1].time);
		auto const side = [](const Route& route) {
			auto const extreme = std::max_element(route.points.begin(), route.points.end(), [](const MapCoordF& a, const MapCoordF& b) { return std::abs(a.y()) < std::abs(b.y()); });
			return extreme->y();
		};
		QVERIFY(side(routes[0]) < 0);
		QVERIFY(std::any_of(routes.begin(), routes.end(), [&side](const Route& route) { return side(route) > 0; }));
		
		options.num_routes = 1;
		QCOMPARE(int(RouteFinder(map, extent, options).findRoutes(from, to).size()), 1);
	}
	
	void climbTest()
	{
		Map map;
		setupMap(map);
		RouteFinder finder(map, extent, coarse());
		// A steep ridge with a pass in the north
		std::vector<float> elevations;
		for (int y = 0; y < finder.size().height(); ++y)
		{
			for (int x = 0; x < finder.size().width(); ++x)
			{
				auto const map_x = finder.extent().left() + (x + 0.5) * finder.extent().width() / finder.size().width();
				auto const map_y = finder.extent().top() + (y + 0.5) * finder.extent().height() / finder.size().height();
				auto const height = 60 * qBound(0.0, (map_y + 30) / 10, 1.0);
				elevations.push_back(float(500 + height * std::max(0.0, 1 - std::abs(map_x) / 20)));
			}
		}
		finder.setElevations(elevations);
		auto const direct = finder.evaluate({from, to});
		QVERIFY2(std::abs(direct.climb - 60) < 1, qPrintable(QString::number(direct.climb)));
		QVERIFY(std::abs(direct.time - expectedTime(1000, RouteFinder::default_speed) - expectedTime(600, 1)) < 3);
		auto const routes = finder.findRoutes(from, to);
		QVERIFY(!routes.empty());
		QVERIFY(routes.front().climb < 15);
		QVERIFY(routes.front().time < direct.time);
	}
	
	void controlOnBarrierTest()
	{
		Map map;
		setupMap(map);
		addArea(map, 521, { 49, -1, 2, 2 });
		auto const routes = RouteFinder(map, extent, coarse()).findRoutes(from, to);
		QVERIFY(!routes.empty());
		QVERIFY(std::isfinite(routes.front().time));
		QCOMPARE(routes.front().points.back(), to);
		
		// Surrounded by barriers, or outside
		addArea(map, 521, { 40, -10, 20, 20 });
		QVERIFY(RouteFinder(map, extent, coarse()).findRoutes(from, to).empty());
		QVERIFY(RouteFinder(map, extent, coarse()).findRoutes(from, {500, 0}).empty());
	}
	
	void oldNumbersTest()
	{
		Map map;
		setupMap(map);
		auto const* river = addSymbol<LineSymbol>(map, 304);
		QCOMPARE(int(RouteFinder::runnability(*river, false, false).kind), int(RouteFinder::Runnability::Obstacle));
		QCOMPARE(int(RouteFinder::runnability(*river, false, true).kind), int(RouteFinder::Runnability::Water));
		QVERIFY(!RouteFinder::usesOldNumbers(map));
		map.setSymbolSetId(QStringLiteral("ISOM2000"));
		QVERIFY(RouteFinder::usesOldNumbers(map));
		QVERIFY(RouteFinder::isSupported(map));
		map.setSymbolSetId(QStringLiteral("ISMTBOM"));
		QVERIFY(!RouteFinder::isSupported(map));
	}
	
	void cancelTest()
	{
		Map map;
		setupMap(map);
		QVERIFY(RouteFinder(map, extent, coarse()).findRoutes(from, to, []() { return true; }).empty());
	}
	
	void featureTest()
	{
		Map map;
		setupMap(map);
		QString error;
		QVERIFY(MapRouteFeature::analyze(map, {}, {}, {}, &error).empty());
		QVERIFY(!error.isEmpty());
		
		CourseSetting setting;
		for (int i = 0; i < 3; ++i)
		{
			CourseControl control;
			control.type = i == 0 ? CourseControl::Start : CourseControl::Control;
			control.code = QString::number(31 + i);
			control.position = MapCoord(20.0 * i, 10.0 * (i % 2));
			setting.controls.push_back(control);
		}
		Course course;
		course.sequence = QStringLiteral("31 32 33");
		setting.courses.push_back(course);
		map.setCourseSetting(setting);
		CourseView view;
		view.course = 0;
		map.setCourseView(view);
		
		error.clear();
		auto const legs = MapRouteFeature::analyze(map, {}, {}, {}, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(int(legs.size()), 2);
		QCOMPARE(legs[0].name, QStringLiteral("31 - 32"));
		QVERIFY(!legs[0].routes.empty());
		
		auto const count = map.courseLayer().map().getNumObjects();
		auto num_routes = 0;
		for (auto const& leg : legs)
			num_routes += int(leg.routes.size());
		MapRouteFeature::displayRoutes(map, legs);
		QCOMPARE(map.courseLayer().map().getNumObjects(), count + num_routes);
		MapRouteFeature::displayRoutes(map, {});
		QCOMPARE(map.courseLayer().map().getNumObjects(), count);
		QCOMPARE(map.getNumObjects(), 0);
		
		QCOMPARE(MapRouteFeature::formatTime(125), QStringLiteral("2:05"));
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "offscreen");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(RouteFinderTest)
#include "route_finder_t.moc"
