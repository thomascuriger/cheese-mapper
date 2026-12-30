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
#include <memory>
#include <vector>

#include <QtTest>
#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include "core/file_backup.h"
#include "core/map.h"
#include "core/map_color.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/map_view.h"
#include "core/objects/object.h"
#include "core/objects/object_checks.h"
#include "core/objects/object_geometry.h"
#include "core/objects/object_mover.h"
#include "core/symbols/area_symbol.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/point_symbol.h"
#include "templates/template.h"
#include "templates/template_placeholder.h"
#include "undo/undo.h"
#include "undo/undo_manager.h"

using namespace OpenOrienteering;


namespace {

/// A map with some simple symbols
struct TestMap
{
	Map map;
	MapColor* black;
	MapColor* brown;
	LineSymbol* path;
	LineSymbol* road;
	LineSymbol* contour;
	AreaSymbol* area;
	PointSymbol* point;
	
	TestMap()
	{
		black = new MapColor(QStringLiteral("black"), 0);
		black->setCmyk(MapColorCmyk(0.0f, 0.0f, 0.0f, 1.0f));
		map.addColor(black, 0);
		brown = new MapColor(QStringLiteral("brown"), 1);
		brown->setCmyk(MapColorCmyk(0.0f, 0.5f, 1.0f, 0.2f));
		map.addColor(brown, 1);
		
		path = makeLine(black, 0.2);
		road = makeLine(black, 0.4);
		contour = makeLine(brown, 0.14);
		area = new AreaSymbol();
		area->setColor(black);
		map.addSymbol(area, map.getNumSymbols());
		point = new PointSymbol();
		point->setRotatable(true);
		map.addSymbol(point, map.getNumSymbols());
	}
	
	LineSymbol* makeLine(MapColor* color, double width)
	{
		auto* symbol = new LineSymbol();
		symbol->setLineWidth(width);
		symbol->setColor(color);
		map.addSymbol(symbol, map.getNumSymbols());
		return symbol;
	}
	
	PathObject* add(const Symbol* symbol, const MapCoordVector& coords)
	{
		auto* object = new PathObject(symbol, coords);
		map.addObject(object);
		return object;
	}
	
	std::vector<ObjectProblem> check(ObjectProblem::Types types, double value = 0.25)
	{
		ObjectCheckOptions options;
		options.types = types;
		options.end_tolerance = value;
		options.minimum_gap = value;
		return findObjectProblems(*map.getCurrentPart(), options);
	}
	
	int numObjects() { return map.getCurrentPart()->getNumObjects(); }
};

MapCoordVector rectangle(double x, double y, double width, double height)
{
	return { {x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}, MapCoord{x, y, MapCoord::ClosePoint} };
}

constexpr auto line_ends = ObjectProblem::Types{ObjectProblem::Undershoot | ObjectProblem::Overshoot};

}  // namespace


/**
 * @test Tests checking and fixing objects, and operations on the geometry.
 */
class ObjectChecksTest : public QObject
{
	Q_OBJECT
	
private slots:
	void minimumSizeTest()
	{
		TestMap t;
		t.path->setMinimumLength(1000);
		t.area->setMinimumArea(500);
		auto* short_line = t.add(t.path, {{0.0, 0.0}, {0.5, 0.0}});
		t.add(t.path, {{0.0, 5.0}, {5.0, 5.0}});
		auto* small_area = t.add(t.area, rectangle(10, 0, 0.5, 0.5));
		t.add(t.area, rectangle(20, 0, 5, 5));
		
		auto problems = t.check(ObjectProblem::LineTooShort | ObjectProblem::AreaTooSmall);
		QCOMPARE(int(problems.size()), 2);
		QCOMPARE(problems[0].type, ObjectProblem::LineTooShort);
		QCOMPARE(problems[0].object, short_line);
		QCOMPARE(problems[0].value, 0.5);
		QCOMPARE(problems[0].required, 1.0);
		QCOMPARE(problems[1].type, ObjectProblem::AreaTooSmall);
		QCOMPARE(problems[1].object, small_area);
		QCOMPARE(problems[1].value, 0.25);
		QCOMPARE(problems[1].required, 0.5);
		
		// Only the selected types
		QCOMPARE(int(t.check(ObjectProblem::AreaTooSmall).size()), 1);
		
		// Hidden symbols are ignored.
		t.path->setHidden(true);
		QCOMPARE(int(t.check(ObjectProblem::LineTooShort).size()), 0);
		
		// Not fixable
		QVERIFY(!fixObjectProblems(t.map, *t.map.getCurrentPart(), problems));
		QCOMPARE(t.numObjects(), 4);
	}
	
	void duplicatesTest()
	{
		TestMap t;
		auto* original = t.add(t.path, {{0.0, 0.0}, {5.0, 0.0}});
		auto* duplicate = t.add(t.path, {{0.0, 0.0}, {5.0, 0.0}});
		t.add(t.road, {{0.0, 0.0}, {5.0, 0.0}});  // other symbol
		t.add(t.path, {{0.0, 0.0}, {5.0, 1.0}});  // other geometry
		auto* tagged = t.add(t.path, {{0.0, 0.0}, {5.0, 0.0}});
		tagged->setTag(QStringLiteral("name"), QStringLiteral("value"));
		
		auto const problems = t.check(ObjectProblem::Duplicate);
		QCOMPARE(int(problems.size()), 1);
		QCOMPARE(problems[0].object, duplicate);
		QCOMPARE(problems[0].other, original);
		
		auto undo_step = fixObjectProblems(t.map, *t.map.getCurrentPart(), problems);
		QVERIFY(bool(undo_step));
		t.map.push(undo_step.release());
		QCOMPARE(t.numObjects(), 4);
		QVERIFY(!t.map.getCurrentPart()->contains(duplicate));
		QVERIFY(t.check(ObjectProblem::Duplicate).empty());
		
		t.map.undoManager().undo();
		QCOMPARE(t.numObjects(), 5);
		QCOMPARE(int(t.check(ObjectProblem::Duplicate).size()), 1);
		t.map.undoManager().redo();
		QCOMPARE(t.numObjects(), 4);
	}
	
	void protectedSymbolTest()
	{
		TestMap t;
		t.add(t.path, {{0.0, 0.0}, {5.0, 0.0}});
		t.add(t.path, {{0.0, 0.0}, {5.0, 0.0}});
		t.path->setProtected(true);
		auto const problems = t.check(ObjectProblem::Duplicate);
		QCOMPARE(int(problems.size()), 1);
		QVERIFY(!fixObjectProblems(t.map, *t.map.getCurrentPart(), problems));
		QCOMPARE(t.numObjects(), 2);
	}
	
	void invalidGeometryTest()
	{
		TestMap t;
		auto* no_length = t.add(t.path, {{1.0, 1.0}, {1.0, 1.0}});
		auto* two_points = t.add(t.area, {{0.0, 0.0}, {5.0, 0.0}});
		t.add(t.path, {{0.0, 0.0}, {5.0, 0.0}});
		
		auto const problems = t.check(ObjectProblem::InvalidGeometry);
		QCOMPARE(int(problems.size()), 2);
		QCOMPARE(problems[0].object, no_length);
		QCOMPARE(problems[1].object, two_points);
		
		auto undo_step = fixObjectProblems(t.map, *t.map.getCurrentPart(), problems);
		QVERIFY(bool(undo_step));
		QCOMPARE(t.numObjects(), 1);
	}
	
	void selfIntersectionTest()
	{
		TestMap t;
		t.add(t.area, rectangle(0, 0, 5, 5));
		auto* bow_tie = t.add(t.area, {{10.0, 0.0}, {14.0, 4.0}, {14.0, 0.0}, {10.0, 4.0}, MapCoord{10.0, 0.0, MapCoord::ClosePoint}});
		
		auto const problems = t.check(ObjectProblem::SelfIntersection);
		QCOMPARE(int(problems.size()), 1);
		QCOMPARE(problems[0].object, bow_tie);
		QCOMPARE(problems[0].position.x(), 12.0);
		QCOMPARE(problems[0].position.y(), 2.0);
	}
	
	void undershootTest()
	{
		TestMap t;
		auto* road = t.add(t.road, {{0.0, 0.0}, {10.0, 0.0}});
		auto* path = t.add(t.path, {{5.0, 5.0}, {5.0, 0.2}});
		t.add(t.path, {{7.0, 5.0}, {7.0, 0.0}});       // connected
		t.add(t.path, {{8.0, 5.0}, {8.0, 1.0}});       // too far away
		t.add(t.contour, {{9.0, 5.0}, {9.0, 0.2}});    // other color
		
		auto const problems = t.check(line_ends);
		QCOMPARE(int(problems.size()), 1);
		QCOMPARE(problems[0].type, ObjectProblem::Undershoot);
		QCOMPARE(problems[0].object, path);
		QCOMPARE(problems[0].other, road);
		QVERIFY(!problems[0].at_start);
		
		auto undo_step = fixObjectProblems(t.map, *t.map.getCurrentPart(), problems);
		QVERIFY(bool(undo_step));
		t.map.push(undo_step.release());
		QCOMPARE(path->getCoordinate(1), MapCoord(5.0, 0.0));
		QVERIFY(t.check(line_ends).empty());
		
		t.map.undoManager().undo();
		QCOMPARE(int(t.check(line_ends).size()), 1);
	}
	
	void overshootTest()
	{
		TestMap t;
		t.add(t.road, {{0.0, 0.0}, {10.0, 0.0}});
		t.add(t.road, {{0.0, 5.0}, {10.0, 5.0}});
		// Overshoots at both ends
		auto* path = t.add(t.path, {{5.0, -0.2}, {5.0, 5.1}});
		
		auto const problems = t.check(line_ends);
		QCOMPARE(int(problems.size()), 2);
		QCOMPARE(problems[0].type, ObjectProblem::Overshoot);
		QCOMPARE(problems[1].type, ObjectProblem::Overshoot);
		
		auto undo_step = fixObjectProblems(t.map, *t.map.getCurrentPart(), problems);
		QVERIFY(bool(undo_step));
		QCOMPARE(int(path->getCoordinateCount()), 2);
		QCOMPARE(MapCoordF(path->getCoordinate(0)), MapCoordF(5.0, 0.0));
		QCOMPARE(MapCoordF(path->getCoordinate(1)), MapCoordF(5.0, 5.0));
		QVERIFY(t.check(line_ends).empty());
	}
	
	void facingLineEndsTest()
	{
		// Two line ends next to each other must not just swap their positions.
		TestMap t;
		t.add(t.path, {{0.0, 0.0}, {5.0, 0.0}});
		t.add(t.path, {{5.2, 0.0}, {10.0, 0.0}});
		auto const problems = t.check(line_ends);
		QCOMPARE(int(problems.size()), 2);
		auto undo_step = fixObjectProblems(t.map, *t.map.getCurrentPart(), problems);
		QVERIFY(bool(undo_step));
		QVERIFY(t.check(line_ends).empty());
	}
	
	void gapTest()
	{
		TestMap t;
		// Line widths are 0.2 mm, so this gap is 0.1 mm.
		auto* first = t.add(t.path, {{0.0, 0.0}, {50.0, 0.0}});
		auto* second = t.add(t.path, {{0.0, 0.3}, {50.0, 0.3}});
		t.add(t.path, {{0.0, 2.0}, {50.0, 2.0}});      // far away
		t.add(t.path, {{25.0, 2.0}, {25.0, 5.0}});     // connected
		t.add(t.contour, {{0.0, 2.2}, {20.0, 2.2}});   // other color
		
		auto const problems = t.check(ObjectProblem::GapTooSmall, 0.15);
		QCOMPARE(int(problems.size()), 1);
		QCOMPARE(problems[0].object, first);
		QCOMPARE(problems[0].other, second);
		QVERIFY(qAbs(problems[0].value - 0.1) < 0.0001);
		QCOMPARE(problems[0].required, 0.15);
		QVERIFY(t.check(ObjectProblem::GapTooSmall, 0.09).empty());
	}
	
	void mirrorTest()
	{
		TestMap t;
		PathObject path(t.path, {{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}});
		mirrorObject(path, MapCoordF(1.0, 0.0), Qt::Horizontal);
		// The direction is reversed.
		QCOMPARE(path.getCoordinate(0), MapCoord(0.0, 1.0));
		QCOMPARE(path.getCoordinate(1), MapCoord(0.0, 0.0));
		QCOMPARE(path.getCoordinate(2), MapCoord(2.0, 0.0));
		mirrorObject(path, MapCoordF(1.0, 0.0), Qt::Horizontal);
		QCOMPARE(path.getCoordinate(0), MapCoord(0.0, 0.0));
		QCOMPARE(path.getCoordinate(2), MapCoord(2.0, 1.0));
		
		PointObject point(t.point);
		point.setPosition(MapCoord(3.0, 2.0));
		point.setRotation(0.5);
		mirrorObject(point, MapCoordF(1.0, 1.0), Qt::Vertical);
		QCOMPARE(point.getCoord(), MapCoord(3.0, 0.0));
		QCOMPARE(point.getRotation(), M_PI - 0.5);
	}
	
	void parallelLineTest()
	{
		TestMap t;
		PathObject path(t.path, {{0.0, 0.0}, {10.0, 0.0}});
		// The y axis points down, so the right side has got a positive y.
		auto right = makeParallelPath(path, 1.0);
		QVERIFY(bool(right));
		QCOMPARE(int(right->getCoordinateCount()), 2);
		QCOMPARE(right->getCoordinate(0).y(), 1.0);
		QCOMPARE(right->getCoordinate(1).y(), 1.0);
		QCOMPARE(right->getCoordinate(1).x(), 10.0);
		QVERIFY(right->getSymbol() == t.path);
		auto left = makeParallelPath(path, -1.0);
		QVERIFY(bool(left));
		QCOMPARE(left->getCoordinate(0).y(), -1.0);
	}
	
	void parallelAreaTest()
	{
		TestMap t;
		auto coords = rectangle(0, 0, 10, 10);
		for (int i = 0; i < 2; ++i)
		{
			PathObject area(t.area, coords);
			auto larger = makeParallelPath(area, 1.0);
			QVERIFY(bool(larger));
			larger->update();
			QVERIFY(larger->parts().front().isClosed());
			QVERIFY(qAbs(larger->calculatePaperArea() - 144.0) < 0.01);
			auto smaller = makeParallelPath(area, -1.0);
			QVERIFY(bool(smaller));
			smaller->update();
			QVERIFY(qAbs(smaller->calculatePaperArea() - 64.0) < 0.01);
			QVERIFY(!makeParallelPath(area, -6.0));
			
			// Next run: other direction
			std::reverse(begin(coords), end(coords));
			coords.front().setClosePoint(false);
			coords.back().setClosePoint(true);
		}
	}
	
	void parallelAreaWithHoleTest()
	{
		TestMap t;
		auto outline = rectangle(0, 0, 10, 10);
		outline.back().setHolePoint(true);
		PathObject area(t.area, outline);
		PathObject hole(t.area, rectangle(4, 4, 2, 2));
		area.appendPath(&hole);
		area.update();
		QCOMPARE(int(area.parts().size()), 2);
		QVERIFY(qAbs(area.calculatePaperArea() - 96.0) < 0.01);
		
		// The outline grows, the hole shrinks.
		auto larger = makeParallelPath(area, 0.5);
		QVERIFY(bool(larger));
		larger->update();
		QCOMPARE(int(larger->parts().size()), 2);
		QVERIFY(qAbs(larger->calculatePaperArea() - (121.0 - 1.0)) < 0.01);
		
		// The hole is closed.
		auto closed = makeParallelPath(area, 1.5);
		QVERIFY(bool(closed));
		closed->update();
		QCOMPARE(int(closed->parts().size()), 1);
	}
	
	void congruentPointsTest()
	{
		TestMap t;
		auto* left = t.add(t.area, rectangle(0, 0, 5, 5));
		auto* right = t.add(t.area, rectangle(5, 0, 5, 5));
		
		// Without the congruent point, only one object is modified.
		ObjectMover single(&t.map, MapCoordF(5, 0));
		single.addPoint(left, 1);
		single.move(0, 0, ObjectMover::Never);
		
		ObjectMover mover(&t.map, MapCoordF(5, 0));
		mover.addPoint(left, 1);
		QCOMPARE(mover.addCongruentPoints(right), 2);  // start point and closing point
		mover.move(MapCoordF(6, -1), ObjectMover::Never);
		QCOMPARE(left->getCoordinate(1), MapCoord(6.0, -1.0));
		QCOMPARE(right->getCoordinate(0), MapCoord(6.0, -1.0));
		QCOMPARE(right->getCoordinate(4).nativeX(), 6000);
		QCOMPARE(right->getCoordinate(4).nativeY(), -1000);
		QCOMPARE(right->getCoordinate(1), MapCoord(10.0, 0.0));
		QCOMPARE(left->getCoordinate(0), MapCoord(0.0, 0.0));
	}
	
	void backupTest()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		auto const path = QDir(dir.path()).filePath(QStringLiteral("map.omap"));
		auto const write = [&path](const QByteArray& data) {
			QFile file(path);
			return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
		};
		auto const read_backup = [&path]() {
			QFile file(backupPath(path));
			return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
		};
		
		QVERIFY(!createBackup(path));  // no such file
		QVERIFY(write("first"));
		QVERIFY(createBackup(path));
		QCOMPARE(read_backup(), QByteArray("first"));
		QVERIFY(write("second"));
		QCOMPARE(read_backup(), QByteArray("first"));
		QVERIFY(createBackup(path));
		QCOMPARE(read_backup(), QByteArray("second"));
	}
	
	void favoriteTemplatesTest()
	{
		Map map;
		MapView view(&map);
		QVERIFY(!view.showNextFavoriteTemplate());
		
		for (int i = 0; i < 4; ++i)
			map.addTemplate(-1, std::make_unique<TemplatePlaceholder>("TemplateImage", QString::number(i), &map));
		QCOMPARE(map.getNumTemplates(), 4);
		QVERIFY(!view.showNextFavoriteTemplate());
		
		for (int i = 1; i < 4; ++i)
			map.getTemplate(i)->setFavorite(true);
		auto const visible = [&]() {
			QString result;
			for (int i = 0; i < 4; ++i)
				result += QLatin1Char(view.getTemplateVisibility(map.getTemplate(i)).visible ? '1' : '0');
			return result;
		};
		QCOMPARE(visible(), QStringLiteral("1111"));
		QCOMPARE(view.showNextFavoriteTemplate(), map.getTemplate(2));
		QCOMPARE(visible(), QStringLiteral("1010"));
		QCOMPARE(view.showNextFavoriteTemplate(), map.getTemplate(3));
		QCOMPARE(view.showNextFavoriteTemplate(), map.getTemplate(1));
		QCOMPARE(visible(), QStringLiteral("1100"));
		
		// Showing the current one again when all templates were hidden
		view.setAllTemplatesHidden(true);
		QCOMPARE(view.showNextFavoriteTemplate(), map.getTemplate(1));
		QVERIFY(!view.areAllTemplatesHidden());
	}
	
	void favoriteTemplateFileFormatTest()
	{
		for (auto favorite : { true, false })
		{
			Map map;
			TemplatePlaceholder temp("TemplateImage", QStringLiteral("image.png"), &map);
			temp.setFavorite(favorite);
			QBuffer buffer;
			buffer.open(QIODevice::ReadWrite);
			{
				QXmlStreamWriter xml(&buffer);
				temp.saveTemplateConfiguration(xml, true);
			}
			QCOMPARE(buffer.data().contains("favorite"), favorite);
			buffer.seek(0);
			QXmlStreamReader xml(&buffer);
			QVERIFY(xml.readNextStartElement());
			bool open = false;
			auto loaded = Template::loadTemplateConfiguration(xml, map, open);
			QVERIFY(bool(loaded));
			QCOMPARE(loaded->isFavorite(), favorite);
		}
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "minimal");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(ObjectChecksTest)
#include "object_checks_t.moc"
