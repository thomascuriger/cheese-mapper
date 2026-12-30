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

#include <QtTest>
#include <QObject>
#include <QString>

#include "core/map.h"
#include "core/map_coord.h"
#include "core/map_diff.h"
#include "core/map_part.h"
#include "core/objects/object.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/point_symbol.h"
#include "undo/undo.h"
#include "undo/undo_manager.h"

using namespace OpenOrienteering;


/**
 * @test Tests comparing and merging maps.
 */
class MapDiffTest : public QObject
{
	Q_OBJECT
	
	/// Creates independent maps with the same symbols and objects
	static std::unique_ptr<Map> makeMap()
	{
		auto map = std::make_unique<Map>();
		auto* line = new LineSymbol();
		line->setNumberComponent(0, 1);
		line->setName(QStringLiteral("line"));
		map->addSymbol(line, 0);
		auto* point = new PointSymbol();
		point->setNumberComponent(0, 2);
		point->setName(QStringLiteral("point"));
		map->addSymbol(point, 1);
		
		addLine(*map, { {0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {20.0, 10.0} });
		addLine(*map, { {0.0, 50.0}, {10.0, 50.0} });
		addPoint(*map, {100.0, 100.0});
		return map;
	}
	
	static PathObject* addLine(Map& map, const MapCoordVector& coords)
	{
		auto* object = new PathObject(map.getSymbol(0), coords);
		map.addObject(object);
		return object;
	}
	
	static PointObject* addPoint(Map& map, const MapCoord& coord)
	{
		auto* object = new PointObject(map.getSymbol(1));
		object->setPosition(coord);
		map.addObject(object);
		return object;
	}
	
	static Object* object(Map& map, int index)
	{
		return map.getPart(0)->getObject(index);
	}
	
private slots:
	void equalMapsTest()
	{
		auto first = makeMap();
		auto second = makeMap();
		QVERIFY(haveSameCoordinates(*first, *second));
		QVERIFY(compareMaps(*first, *second).empty());
		
		// Duplicates are different from single objects.
		addPoint(*second, {100.0, 100.0});
		auto const differences = compareMaps(*first, *second);
		QCOMPARE(int(differences.size()), 1);
		QCOMPARE(differences.front().type, MapDifference::Added);
		
		second->setScaleDenominator(first->getScaleDenominator() + 1000);
		QVERIFY(!haveSameCoordinates(*first, *second));
	}
	
	void compareTest()
	{
		auto first = makeMap();
		auto second = makeMap();
		object(*second, 0)->asPath()->setCoordinate(1, {11.0, 1.0});  // edited
		object(*second, 2)->asPoint()->setPosition(MapCoord{101.0, 100.0});  // moved
		second->deleteObject(object(*second, 1));
		auto* added = addPoint(*second, {0.0, 0.0});
		
		auto const differences = compareMaps(*first, *second);
		QCOMPARE(int(differences.size()), 4);
		auto changed = 0;
		for (auto const& difference : differences)
		{
			switch (difference.type)
			{
			case MapDifference::Added:
				QCOMPARE(difference.after, static_cast<const Object*>(added));
				break;
			case MapDifference::Removed:
				QCOMPARE(difference.before, static_cast<const Object*>(object(*first, 1)));
				break;
			case MapDifference::Changed:
				++changed;
				QCOMPARE(difference.before->getType(), difference.after->getType());
				QVERIFY(difference.extent().isValid());
				break;
			}
		}
		QCOMPARE(changed, 2);
	}
	
	void tagsTest()
	{
		auto first = makeMap();
		auto second = makeMap();
		object(*second, 0)->setTag(QStringLiteral("a"), QStringLiteral("b"));
		auto const differences = compareMaps(*first, *second);
		QCOMPARE(int(differences.size()), 1);
		QCOMPARE(differences.front().type, MapDifference::Changed);
	}
	
	void applyTest()
	{
		auto first = makeMap();
		auto second = makeMap();
		object(*second, 0)->asPath()->setCoordinate(1, {11.0, 1.0});
		second->deleteObject(object(*second, 1));
		auto* symbol = new PointSymbol();
		symbol->setNumberComponent(0, 3);
		symbol->setName(QStringLiteral("new"));
		second->addSymbol(symbol, 2);
		addPoint(*second, {5.0, 5.0})->setSymbol(symbol, true);
		
		auto const differences = compareMaps(*first, *second);
		QCOMPARE(int(differences.size()), 3);
		auto undo_step = applyDifferences(*first, *second, differences);
		QVERIFY(bool(undo_step));
		first->push(undo_step.release());
		QVERIFY(compareMaps(*first, *second).empty());
		QCOMPARE(first->getNumSymbols(), 3);
		// All symbols belong to the right map.
		for (int i = 0; i < first->getNumObjects(); ++i)
			QVERIFY(first->findSymbolIndex(object(*first, i)->getSymbol()) >= 0);
		
		first->undoManager().undo();
		QVERIFY(compareMaps(*first, *makeMap()).empty());
		first->undoManager().redo();
		QVERIFY(compareMaps(*first, *second).empty());
	}
	
	void partsTest()
	{
		auto first = makeMap();
		auto second = makeMap();
		auto* part = new MapPart(QStringLiteral("extra"), second.get());
		second->addPart(part, 1);
		auto* object = new PointObject(second->getSymbol(1));
		part->addObject(object);
		
		auto undo_step = applyDifferences(*first, *second, compareMaps(*first, *second));
		QVERIFY(bool(undo_step));
		first->push(undo_step.release());
		QCOMPARE(first->getNumParts(), 2);
		QCOMPARE(first->getPart(1)->getName(), QStringLiteral("extra"));
		QCOMPARE(first->getPart(1)->getNumObjects(), 1);
		first->undoManager().undo();
		QCOMPARE(first->getNumParts(), 1);
		QCOMPARE(first->getNumObjects(), 3);
	}
	
	void mergeTest()
	{
		auto base = makeMap();
		auto target = makeMap();
		auto other = makeMap();
		
		// Independent changes
		object(*target, 0)->asPath()->setCoordinate(1, {11.0, 1.0});
		object(*other, 1)->asPath()->setCoordinate(1, {11.0, 51.0});
		addPoint(*target, {1.0, 1.0});
		addPoint(*other, {2.0, 2.0});
		// The same change in both maps
		addPoint(*target, {3.0, 3.0});
		addPoint(*other, {3.0, 3.0});
		
		auto const result = mergeChanges(*target, *base, *other);
		QCOMPARE(int(result.changes.size()), 2);
		QCOMPARE(int(result.conflicts.size()), 0);
		target->push(applyDifferences(*target, *other, result.changes).release());
		QCOMPARE(target->getNumObjects(), 6);
		QCOMPARE(object(*target, 0)->asPath()->getCoordinate(1), MapCoord(11.0, 1.0));
		QCOMPARE(object(*target, 1)->asPath()->getCoordinate(1), MapCoord(11.0, 51.0));
		// Merging again has got no effect.
		QVERIFY(mergeChanges(*target, *base, *other).changes.empty());
	}
	
	void conflictsTest()
	{
		auto base = makeMap();
		auto target = makeMap();
		auto other = makeMap();
		object(*target, 0)->asPath()->setCoordinate(1, {11.0, 1.0});
		object(*other, 0)->asPath()->setCoordinate(1, {12.0, 2.0});
		object(*other, 2)->asPoint()->setPosition(MapCoord{101.0, 100.0});
		target->deleteObject(object(*target, 2));
		
		auto const result = mergeChanges(*target, *base, *other);
		QVERIFY(result.changes.empty());
		QCOMPARE(int(result.conflicts.size()), 2);
		
		// Applying conflicts means to prefer the other map.
		target->push(applyDifferences(*target, *other, result.conflicts).release());
		QVERIFY(compareMaps(*target, *other).empty());
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "minimal");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(MapDiffTest)
#include "map_diff_t.moc"
