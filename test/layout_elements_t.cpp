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
#include <QByteArray>
#include <QCryptographicHash>
#include <QObject>
#include <QRectF>
#include <QString>

#include "core/map.h"
#include "core/map_coord.h"
#include "core/objects/layout_elements.h"
#include "core/objects/object.h"
#include "core/objects/text_object.h"
#include "core/symbols/area_symbol.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/point_symbol.h"
#include "core/symbols/text_symbol.h"
#include "util/qr_code.h"

using namespace OpenOrienteering;


/**
 * @test Tests scale bar, legend, and QR code.
 */
class LayoutElementsTest : public QObject
{
	Q_OBJECT
	
private slots:
	void qrCodeTest_data()
	{
		// The hashes were created with an independent implementation (python-qrcode).
		QTest::addColumn<QByteArray>("data");
		QTest::addColumn<int>("size");
		QTest::addColumn<int>("mask");
		QTest::addColumn<QByteArray>("hash");
		
		auto const url = QByteArray("https://www.openorienteering.org/");
		QTest::newRow("version 1, mask 0") << QByteArray("A") << 21 << 0 << QByteArray("6705822aa008e86491f98304c134ffe1");
		QTest::newRow("version 1, mask 7") << QByteArray("A") << 21 << 7 << QByteArray("e114dd78b8293d5bfe182e1bcd9bfc85");
		QTest::newRow("version 3, mask 0") << url << 29 << 0 << QByteArray("82541b0e03b10598fbcdaa1676f0b7c1");
		QTest::newRow("version 3, mask 1") << url << 29 << 1 << QByteArray("4b40134fee77a29cef00eb496c0c536b");
		QTest::newRow("version 3, mask 2") << url << 29 << 2 << QByteArray("415ca51de654fe6660725b9313cdbe13");
		QTest::newRow("version 3, mask 3") << url << 29 << 3 << QByteArray("664038beb1338cf51f1c325db280391b");
		QTest::newRow("version 3, mask 4") << url << 29 << 4 << QByteArray("96e6e41c8531728cb40e761c3b38d195");
		QTest::newRow("version 3, mask 5") << url << 29 << 5 << QByteArray("5ad9adda1b1bde13cf441a398d7a57de");
		QTest::newRow("version 3, mask 6") << url << 29 << 6 << QByteArray("362d2213af43a07903dd1d121678f70b");
		QTest::newRow("version 3, mask 7") << url << 29 << 7 << QByteArray("80d6db833103cfc28c547462cea0e8e2");
		QTest::newRow("version 6, mask 3") << QByteArray(100, 'x') << 41 << 3 << QByteArray("7fa1ade7ae59a114049e32f011aa00c9");
		QTest::newRow("version 10, mask 5") << QByteArray("0123456789abcdef").repeated(13) << 57 << 5 << QByteArray("ada83d294aed50ea5a69bd1b18cd170f");
	}
	
	void qrCodeTest()
	{
		QFETCH(QByteArray, data);
		QFETCH(int, size);
		QFETCH(int, mask);
		QFETCH(QByteArray, hash);
		
		auto const to_string = [](const QrCode& code) {
			QByteArray result;
			for (int y = 0; y < code.size(); ++y)
			{
				for (int x = 0; x < code.size(); ++x)
					result.append(code.isDark(x, y) ? '1' : '0');
			}
			return result;
		};
		auto const code = QrCode(data, mask);
		QVERIFY(code.isValid());
		QCOMPARE(code.size(), size);
		QCOMPARE(QCryptographicHash::hash(to_string(code), QCryptographicHash::Md5).toHex(), hash);
		
		// The automatic mask is one of the possible masks.
		auto const automatic = to_string(QrCode(data));
		auto found = false;
		for (int i = 0; i < 8; ++i)
			found = found || to_string(QrCode(data, i)) == automatic;
		QVERIFY(found);
	}
	
	void qrCodeLimitsTest()
	{
		QVERIFY(!QrCode(QByteArray{}).isValid());
		QVERIFY(QrCode(QByteArray(QrCode::max_length, 'x')).isValid());
		QVERIFY(!QrCode(QByteArray(QrCode::max_length + 1, 'x')).isValid());
	}
	
	void qrCodeObjectTest()
	{
		AreaSymbol symbol;
		auto const objects = LayoutElements::makeQrCode("A", {10.0, 20.0}, 21.0, symbol);
		QCOMPARE(int(objects.size()), 1);
		auto* path = objects.front()->asPath();
		path->update();
		
		// Total area of the dark modules (1 mm² each)
		auto const code = QrCode("A");
		auto dark = 0;
		for (int y = 0; y < code.size(); ++y)
		{
			for (int x = 0; x < code.size(); ++x)
				dark += code.isDark(x, y) ? 1 : 0;
		}
		auto area = 0.0;
		for (auto const& part : path->parts())
			area += part.calculateArea();
		QVERIFY(qAbs(area - dark) < 0.01);
		QVERIFY(LayoutElements::makeQrCode({}, {}, 21.0, symbol).empty());
	}
	
	void scaleBarTest()
	{
		QCOMPARE(LayoutElements::scaleBarSection(10000, 4, 50), 100.0);
		QCOMPARE(LayoutElements::scaleBarSection(4000, 4, 50), 50.0);
		QCOMPARE(LayoutElements::scaleBarSection(15000, 3, 50), 200.0);
		QCOMPARE(LayoutElements::scaleBarSection(1000, 1, 1), 1.0);
		
		LineSymbol line;
		TextSymbol text;
		auto const objects = LayoutElements::makeScaleBar(10000, {5.0, 5.0}, 100, 4, line, text);
		QCOMPARE(int(objects.size()), 1 + 5 * 2);
		auto const* base = objects.front()->asPath();
		QCOMPARE(MapCoordF(base->getCoordinate(0)), MapCoordF(5.0, 5.0));
		QCOMPARE(MapCoordF(base->getCoordinate(1)), MapCoordF(45.0, 5.0));
		QStringList labels;
		for (auto const& object : objects)
		{
			if (object->getType() == Object::Text)
				labels.push_back(object->asText()->getText());
		}
		QCOMPARE(labels, QStringList({QStringLiteral("0"), QStringLiteral("100"), QStringLiteral("200"), QStringLiteral("300"), QStringLiteral("400 m")}));
	}
	
	void legendTest()
	{
		Map map;
		auto const add_symbol = [&map](Symbol* symbol, int number, const char* name) {
			symbol->setNumberComponent(0, number);
			symbol->setName(QString::fromLatin1(name));
			map.addSymbol(symbol, map.getNumSymbols());
			return symbol;
		};
		auto* area = add_symbol(new AreaSymbol(), 3, "area");
		auto* line = add_symbol(new LineSymbol(), 2, "line");
		auto* point = add_symbol(new PointSymbol(), 1, "point");
		auto* text = static_cast<TextSymbol*>(add_symbol(new TextSymbol(), 4, "text"));
		auto* hidden = add_symbol(new PointSymbol(), 5, "hidden");
		hidden->setHidden(true);
		add_symbol(new PointSymbol(), 6, "unused");
		QVERIFY(LayoutElements::legendSymbols(map).empty());
		
		for (auto* symbol : { area, line })
			map.addObject(new PathObject(symbol, { {0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0} }));
		for (auto* symbol : { point, hidden })
			map.addObject(new PointObject(symbol));
		
		auto const symbols = LayoutElements::legendSymbols(map);
		QCOMPARE(int(symbols.size()), 3);
		QCOMPARE(symbols[0], static_cast<const Symbol*>(point));
		QCOMPARE(symbols[1], static_cast<const Symbol*>(line));
		QCOMPARE(symbols[2], static_cast<const Symbol*>(area));
		
		auto const objects = LayoutElements::makeLegend(map, symbols, {0.0, 0.0}, 2, *text);
		QCOMPARE(int(objects.size()), 6);
		QStringList labels;
		for (std::size_t i = 0; i < objects.size(); i += 2)
		{
			QVERIFY(objects[i]->getSymbol() == symbols[i / 2]);
			labels.push_back(objects[i + 1]->asText()->getText());
		}
		QCOMPARE(labels, QStringList({QStringLiteral("point"), QStringLiteral("line"), QStringLiteral("area")}));
		// Two rows, and the third item in the second column
		QVERIFY(objects[2]->getRawCoordinateVector()[0].y() > objects[0]->getRawCoordinateVector()[0].y());
		QVERIFY(objects[4]->getRawCoordinateVector()[0].x() > objects[1]->getRawCoordinateVector()[0].x());
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "offscreen");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(LayoutElementsTest)
#include "layout_elements_t.moc"
