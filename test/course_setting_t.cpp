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
#include <set>
#include <vector>

#include <QtTest>
#include <QAbstractButton>
#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QCoreApplication>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QObject>
#include <QPainter>
#include <QPlainTextEdit>
#include <QString>
#include <QStringList>
#include <QTabBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include "test_config.h"

#include "global.h"
#include "core/courses/course_layer.h"
#include "core/courses/course_setting.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/map_printer.h"
#include "core/objects/object.h"
#include "core/objects/text_object.h"
#include "core/renderables/renderable.h"
#include "core/symbols/symbol.h"
#include "fileformats/course_data_export.h"
#include "gui/main_window.h"
#include "gui/map/map_course_feature.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_widget.h"
#include "gui/course_description_dialog.h"
#include "gui/course_dialogs.h"
#include "gui/widgets/course_bar.h"
#include "gui/widgets/course_widget.h"
#include "tools/course_tool.h"
#include "undo/undo_manager.h"

using namespace OpenOrienteering;


/**
 * @test Tests controls, courses, their display and export.
 */
class CourseSettingTest : public QObject
{
	Q_OBJECT
	
	static QStringList codes(const std::vector<CourseItem>& items)
	{
		QStringList result;
		for (auto const& item : items)
			result.push_back(item.code);
		return result;
	}
	
	static QStringList list(const char* text)
	{
		return QString::fromLatin1(text).split(QLatin1Char(' '));
	}
	
	static CourseControl makeControl(CourseControl::Type type, const char* code, double x, double y)
	{
		CourseControl control;
		control.type = type;
		control.code = QString::fromLatin1(code);
		control.position = MapCoord(x, y);
		return control;
	}
	
	static CourseSetting makeSetting()
	{
		CourseSetting setting;
		setting.event_name = QStringLiteral("Test event");
		setting.controls = {
		    makeControl(CourseControl::Start,   "S1", 0, 0),
		    makeControl(CourseControl::Control, "31", 30, 0),
		    makeControl(CourseControl::Control, "32", 30, 40),
		    makeControl(CourseControl::Control, "33", 0, 40),
		    makeControl(CourseControl::Finish,  "F1", -20, 20),
		};
		setting.controls[1].description = {{ {}, QStringLiteral("1.9"), {}, QStringLiteral("1.5"), QStringLiteral("11.1.1"), {} }};
		Course course;
		course.name = QStringLiteral("Long");
		course.sequence = QStringLiteral("S1 31 32 33 F1");
		course.climb = 55;
		setting.courses = { course };
		return setting;
	}
	
	/// Counts the objects by symbol number
	static int count(Map& layer, const char* number)
	{
		auto result = 0;
		layer.applyOnAllObjects([&](const Object* object) {
			if (object->getSymbol()->getNumberAsString() == QLatin1String(number))
				++result;
		});
		return result;
	}
	
	static QStringList texts(Map& layer, const char* number)
	{
		QStringList result;
		layer.applyOnAllObjects([&](const Object* object) {
			if (object->getSymbol()->getNumberAsString() == QLatin1String(number))
				result.prepend(object->asText()->getText());
		});
		return result;
	}
	
private slots:
	void initTestCase()
	{
		doStaticInitializations();
	}
	
	void sequenceTest()
	{
		QString error;
		auto const simple = CourseSequence::parse(QStringLiteral("S1, 31 32/ 33 F1"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(simple.numVariations(), 1);
		QVERIFY(simple.variationName(0).isEmpty());
		QCOMPARE(codes(simple.items(0)), list("S1 31 32 33 F1"));
		QVERIFY(!simple.items(0)[1].exchange);
		QVERIFY(simple.items(0)[2].exchange);
		QCOMPARE(CourseSetting::mapParts(simple.items(0)), std::vector<std::size_t>({0, 2, 4}));
		
		auto const forks = CourseSequence::parse(QStringLiteral("S1 (31|32 33|) 34 (35|36) F1"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(forks.numVariations(), 6);
		QCOMPARE(forks.variationName(0), QStringLiteral("A-A"));
		QCOMPARE(codes(forks.items(0)), list("S1 31 34 35 F1"));
		QCOMPARE(forks.variationName(3), QStringLiteral("B-B"));
		QCOMPARE(codes(forks.items(3)), list("S1 32 33 34 36 F1"));
		QCOMPARE(codes(forks.items(4)), list("S1 34 35 F1"));
		
		auto const loops = CourseSequence::parse(QStringLiteral("S1 31 [32 33 31 | 34 35 31] F1"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(loops.numVariations(), 2);
		QCOMPARE(loops.variationName(1), QStringLiteral("BA"));
		QCOMPARE(codes(loops.items(1)), list("S1 31 34 35 31 32 33 31 F1"));
	}
	
	void sequenceErrorsTest_data()
	{
		QTest::addColumn<QString>("text");
		for (auto const* text : { "/ 31", "(31|32", "31|32", "(31)", "(31|[32|33])", "(31|32]", "31)", "[1|2|3|4|5|6]" })
			QTest::newRow(text) << QString::fromLatin1(text);
		QTest::newRow("too many variations") << QStringLiteral("[1|2|3|4|5]").repeated(3);
	}
	
	void sequenceErrorsTest()
	{
		QFETCH(QString, text);
		QString error;
		QVERIFY(CourseSequence::parse(text, &error).empty());
		QVERIFY(!error.isEmpty());
	}
	
	void relayTest()
	{
		auto const sequence = CourseSequence::parse(QStringLiteral("S1 (31|32|33) 34 (35|36|37) F1"));
		auto const teams = sequence.assignRelay(20, 3);
		QCOMPARE(int(teams.size()), 20);
		std::set<std::vector<int>> different;
		for (auto const& team : teams)
		{
			QCOMPARE(int(team.size()), 3);
			different.insert(team);
			// Each team visits each control exactly once.
			QStringList forked;
			for (auto variation : team)
			{
				auto const items = codes(sequence.items(variation));
				forked << items[1] << items[3];
			}
			forked.sort();
			QCOMPARE(forked, list("31 32 33 35 36 37"));
		}
		QCOMPARE(int(different.size()), 20);
		
		QString error;
		QVERIFY(sequence.assignRelay(20, 4, &error).empty());
		QVERIFY(!error.isEmpty());
	}
	
	void controlsTest()
	{
		CourseSetting setting;
		QCOMPARE(setting.nextCode(CourseControl::Start), QStringLiteral("S1"));
		// Codes which could be misread upside down are skipped.
		QStringList generated;
		for (int i = 0; i < 70; ++i)
		{
			CourseControl control;
			control.code = setting.nextCode(CourseControl::Control);
			setting.controls.push_back(control);
			generated.push_back(control.code);
		}
		QCOMPARE(generated.front(), QStringLiteral("31"));
		for (auto const* code : { "66", "68", "86", "89", "98", "99" })
			QVERIFY2(!generated.contains(QLatin1String(code)), code);
		QVERIFY(generated.contains(QStringLiteral("69")));
		QVERIFY(generated.contains(QStringLiteral("88")));
		
		setting = makeSetting();
		setting.courses.front().sequence = QStringLiteral("S1 31 (32 / | 33) 31 F1");
		QVERIFY(!setting.renameControl(QStringLiteral("31"), QStringLiteral("32")));
		QVERIFY(!setting.renameControl(QStringLiteral("31"), QStringLiteral("a b")));
		QVERIFY(setting.renameControl(QStringLiteral("31"), QStringLiteral("131")));
		QCOMPARE(setting.courses.front().sequence, QStringLiteral("S1 131 (32 / | 33) 131 F1"));
		setting.removeControl(QStringLiteral("32"));
		QCOMPARE(setting.courses.front().sequence, QStringLiteral("S1 131 ( | 33) 131 F1"));
		QVERIFY(!setting.findControl(QStringLiteral("32")));
	}
	
	void appendTest()
	{
		auto setting = makeSetting();
		setting.controls.push_back(makeControl(CourseControl::Start, "S2", 5, 5));
		auto& sequence = setting.courses.front().sequence;
		sequence.clear();
		for (auto const* code : { "31", "F1", "32", "S1", "33", "S2" })
			setting.appendToCourse(0, QString::fromLatin1(code));
		QCOMPARE(sequence, QStringLiteral("S2 31 32 33 F1"));
	}
	
	void lengthTest()
	{
		auto const setting = makeSetting();
		auto const items = CourseSequence::parse(setting.courses.front().sequence).items(0);
		// 30 + 40 + 30 mm + sqrt(2) * 20 mm
		QVERIFY(qAbs(setting.length(items, 10000) - 1282.84) < 0.1);
	}
	
	void transformTest()
	{
		Map map;
		map.setCourseSetting(makeSetting());
		map.changeScale(map.getScaleDenominator() / 2, 1.0, MapCoord(0.0, 0.0), true, true, true, true);
		QCOMPARE(map.courseSetting().controls[2].position, MapCoord(60.0, 80.0));
		
		// Courses are rotated in the same way as objects.
		map.setCourseSetting(makeSetting());
		auto const symbol = duplicate(*map.courseLayer().symbol(QStringLiteral("702")));
		PointObject object(symbol.get());
		object.setPosition(map.courseSetting().controls[2].position);
		object.rotateAround(MapCoordF(1, 1), 0.5);
		map.rotateMap(0.5, MapCoord(1.0, 1.0), true, true, true);
		QCOMPARE(map.courseSetting().controls[2].position, MapCoord(object.getCoordF()));
	}
	
	void saveAndUndoTest()
	{
		Map map;
		map.changeCourseSetting(makeSetting());
		auto changed = map.courseSetting();
		changed.symbol_scale = 1.5;
		changed.courses.front().num_teams = 5;
		changed.courses.front().num_runners = 3;
		changed.courses.front().has_description_position = true;
		changed.courses.front().description_position = MapCoord(12.0, 34.0);
		map.changeCourseSetting(changed);
		QVERIFY(map.hasUnsavedChanges());
		
		QBuffer buffer;
		buffer.open(QIODevice::WriteOnly);
		QVERIFY(map.exportToIODevice(buffer));
		QBuffer input;
		input.setData(buffer.data());
		input.open(QIODevice::ReadOnly);
		Map loaded;
		QVERIFY(loaded.importFromIODevice(input));
		
		auto const& setting = loaded.courseSetting();
		QCOMPARE(setting.event_name, changed.event_name);
		QCOMPARE(setting.symbol_scale, 1.5);
		QCOMPARE(setting.controls.size(), changed.controls.size());
		for (std::size_t i = 0; i < setting.controls.size(); ++i)
		{
			QCOMPARE(setting.controls[i].type, changed.controls[i].type);
			QCOMPARE(setting.controls[i].code, changed.controls[i].code);
			QCOMPARE(setting.controls[i].position, changed.controls[i].position);
			QVERIFY(setting.controls[i].description == changed.controls[i].description);
		}
		QCOMPARE(int(setting.courses.size()), 1);
		QCOMPARE(setting.courses.front().name, changed.courses.front().name);
		QCOMPARE(setting.courses.front().sequence, changed.courses.front().sequence);
		QCOMPARE(setting.courses.front().climb, 55);
		QCOMPARE(setting.courses.front().num_teams, 5);
		QCOMPARE(setting.courses.front().num_runners, 3);
		QVERIFY(setting.courses.front().has_description_position);
		QCOMPARE(setting.courses.front().description_position, MapCoord(12.0, 34.0));
		
		// Undo also works in the loaded map. There is a request for confirmation.
		QTimer timer;
		connect(&timer, &QTimer::timeout, []() {
			if (auto* message_box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
				message_box->button(QMessageBox::Yes)->click();
		});
		timer.start(20);
		for (auto* m : { &map, &loaded })
		{
			QVERIFY(m->undoManager().canUndo());
			m->undoManager().undo();
			QCOMPARE(m->courseSetting().symbol_scale, 1.0);
			m->undoManager().undo();
			QVERIFY(m->courseSetting().empty());
			m->undoManager().redo();
			m->undoManager().redo();
			QCOMPARE(m->courseSetting().symbol_scale, 1.5);
		}
		
		loaded.reset();
		QVERIFY(loaded.courseSetting().empty());
	}
	
	void layerTest()
	{
		Map map;
		auto setting = makeSetting();
		map.setCourseSetting(setting);
		QVERIFY(map.courseLayer().isValid());
		
		// All controls
		auto& layer = map.courseLayer().map();
		QCOMPARE(count(layer, "701"), 1);
		QCOMPARE(count(layer, "702"), 3);
		QCOMPARE(count(layer, "706"), 1);
		QCOMPARE(count(layer, "704"), 0);
		QCOMPARE(texts(layer, "703"), list("S1 31 32 33 F1"));
		
		// A course with map exchange, visiting a control twice
		setting.courses.front().sequence = QStringLiteral("S1 31 32/ 33 31 F1");
		map.setCourseSetting(setting);
		CourseView view;
		view.course = 0;
		map.setCourseView(view);
		map.courseLayer();
		QCOMPARE(count(layer, "704"), 5);
		QCOMPARE(texts(layer, "703"), list("1/4 2 3"));
		
		view.part = 0;
		map.setCourseView(view);
		map.courseLayer();
		QCOMPARE(count(layer, "704"), 2);
		QCOMPARE(count(layer, "706"), 0);
		QCOMPARE(texts(layer, "703"), list("1 2"));
		view.part = 1;
		map.setCourseView(view);
		map.courseLayer();
		QCOMPARE(count(layer, "704"), 3);
		QCOMPARE(count(layer, "701"), 1);
		QCOMPARE(count(layer, "706"), 1);
		QCOMPARE(texts(layer, "703"), list("3 4"));
		
		view.visible = false;
		map.setCourseView(view);
		QCOMPARE(map.courseLayer().map().getNumObjects(), 0);
		QCOMPARE(map.getNumObjects(), 0);
	}
	
	void descriptionTest()
	{
		Map map;
		auto setting = makeSetting();
		setting.courses.front().has_description_position = true;
		setting.courses.front().description_position = MapCoord(50.0, 0.0);
		map.setCourseSetting(setting);
		CourseView view;
		view.course = 0;
		map.setCourseView(view);
		auto& layer = map.courseLayer().map();
		QCOMPARE(texts(layer, "99.7").mid(0, 3).size(), 3);
		QCOMPARE(texts(layer, "99.8"), list("31 32 33"));
		QCOMPARE(count(layer, "1.9"), 1);     // hill
		QCOMPARE(count(layer, "11.1.1"), 1);  // north side
		QCOMPARE(count(layer, "14.3"), 1);    // route to the finish
		
		// The proposed print area must include the control description.
		QVERIFY(map.calculateExtent().contains(QRectF(51, 1, 46, 30)));
		
		for (int column = 0; column < CourseControl::num_columns; ++column)
			QVERIFY(!map.courseLayer().descriptionSymbols(column).empty());
	}
	
	void editCoursesTest()
	{
		auto setting = makeSetting();
		setting.courses.front().sequence = QStringLiteral("S1 (31 | 32) 33 F1");
		auto& sequence = setting.courses.front().sequence;
		auto items = CourseSequence::parse(sequence).items(1);
		QCOMPARE(items[1].code, QStringLiteral("32"));
		QCOMPARE(items[1].position, 2);
		setting.insertIntoCourse(0, 2, QStringLiteral("33"));
		QCOMPARE(CourseSequence::parse(sequence).items(1).size(), std::size_t(5));
		QCOMPARE(CourseSequence::parse(sequence).items(0).size(), std::size_t(4));
		setting.removeFromCourse(0, 3);
		QCOMPARE(CourseSequence::parse(sequence).items(1).size(), std::size_t(4));
		
		sequence = QStringLiteral("S1 31 32 F1");
		setting.setExchange(0, 1, true);
		QVERIFY(CourseSequence::parse(sequence).items(0)[1].exchange);
		setting.insertIntoCourse(0, 1, QStringLiteral("33"));
		items = CourseSequence::parse(sequence).items(0);
		QCOMPARE(items[2].code, QStringLiteral("33"));
		QVERIFY(items[1].exchange && !items[2].exchange);
		setting.removeFromCourse(0, 1);
		items = CourseSequence::parse(sequence).items(0);
		QCOMPARE(items.size(), std::size_t(4));
		QVERIFY(!items[1].exchange);
		
		QCOMPARE(setting.unusedControls(), list("31"));
		
		// With map exchange, only the legs of the displayed part are available.
		auto with_parts = makeSetting();
		items = CourseSequence::parse(QStringLiteral("S1 31 32/ 33 F1")).items(0);
		auto const finish = MapCoordF(with_parts.findControl(QStringLiteral("F1"))->position);
		QCOMPARE(with_parts.bestInsertion(items, finish, 0, 4), 3);
		QVERIFY(with_parts.bestInsertion(items, finish, 0, 2) < 2);
		QCOMPARE(with_parts.bestInsertion({}, finish, 0, -1), -1);
		items.pop_back();
		QCOMPARE(with_parts.bestInsertion(items, finish, 0, 3), 3);
		setting.duplicateCourse(0);
		QCOMPARE(setting.courses[1].name, QStringLiteral("Long 2"));
		QVERIFY(!setting.renameCourse(1, QStringLiteral("Long")));
		CourseSpecial special;
		special.symbol = QStringLiteral("713");
		special.coords = { MapCoord(1, 2) };
		special.course = QStringLiteral("Long 2");
		setting.specials.push_back(special);
		QVERIFY(setting.renameCourse(1, QStringLiteral("Short")));
		QCOMPARE(setting.specials.front().course, QStringLiteral("Short"));
		QVERIFY(setting.isVisible(setting.specials.front(), 1));
		QVERIFY(!setting.isVisible(setting.specials.front(), 0));
		QVERIFY(!setting.isVisible(setting.specials.front(), -1));
		
		// Bends make the course longer, and follow renamed controls.
		auto const length = setting.length(items, 10000);
		setting.setBends(items[0].code, items[1].code, { MapCoord(0, 500) });
		QVERIFY(setting.length(items, 10000) > length + 5000);
		QVERIFY(setting.renameControl(items[1].code, QStringLiteral("133")));
		QCOMPARE(setting.legs.front().to, QStringLiteral("133"));
		
		// All of this is saved.
		setting.first_code = 101;
		setting.controls.front().has_label_offset = true;
		setting.controls.front().label_offset = MapCoord(3, 4);
		setting.courses[1].score = true;
		setting.courses[1].classes = QStringLiteral("H21, D21");
		setting.courses[0].label = Course::LabelNumberAndCode;
		setting.courses[0].first_number = 5;
		QBuffer buffer;
		buffer.open(QIODevice::ReadWrite);
		QXmlStreamWriter writer(&buffer);
		writer.writeStartDocument();
		setting.save(writer);
		writer.writeEndDocument();
		buffer.seek(0);
		QXmlStreamReader reader(&buffer);
		QVERIFY(reader.readNextStartElement());
		auto const loaded = CourseSetting::load(reader);
		QCOMPARE(loaded.first_code, 101);
		QCOMPARE(loaded.controls.front().label_offset, MapCoord(3, 4));
		QVERIFY(loaded.courses[1].score);
		QVERIFY(!loaded.courses[0].score);
		QCOMPARE(loaded.courses[1].classes, QStringLiteral("H21, D21"));
		QCOMPARE(loaded.courses[0].label, Course::LabelNumberAndCode);
		QCOMPARE(loaded.courses[0].first_number, 5);
		QCOMPARE(int(loaded.legs.size()), 1);
		QCOMPARE(int(loaded.legs.front().bends.size()), 1);
		QCOMPARE(int(loaded.specials.size()), 1);
		QCOMPARE(loaded.specials.front().symbol, QStringLiteral("713"));
		
		setting.duplicateCourse(1);
		QCOMPARE(int(setting.specials.size()), 2);
		QCOMPARE(setting.specials[1].course, setting.courses[2].name);
		setting.removeCourse(2);
		setting.removeCourse(1);
		QVERIFY(setting.specials.empty());
	}
	
	void labelTest()
	{
		Map map;
		auto setting = makeSetting();
		setting.courses.front().sequence = QStringLiteral("S1 31 32 33 F1");
		setting.courses.front().label = Course::LabelNumberAndCode;
		setting.courses.front().first_number = 5;
		map.setCourseSetting(setting);
		CourseView view;
		view.course = 0;
		map.setCourseView(view);
		auto& layer = map.courseLayer().map();
		QCOMPARE(texts(layer, "703"), list("5-31 6-32 7-33"));
		setting.courses.front().score = true;
		map.setCourseSetting(setting);
		map.courseLayer();
		QCOMPARE(texts(layer, "703"), list("31 32 33"));
		QCOMPARE(count(layer, "704"), 0);
	}
	
	void drawingTest()
	{
		Map map;
		map.setCourseSetting(makeSetting());
		QImage image(200, 200, QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::white);
		{
			QPainter painter(&image);
			painter.translate(100, 100);
			painter.scale(2, 2);
			RenderConfig config = { map, QRectF(-50, -50, 100, 100), 2, RenderConfig::NoOptions, 1.0 };
			map.draw(&painter, config);
		}
		// The circle at (30,0) with an inner radius of 2.8 mm
		QCOMPARE(QColor(image.pixel(160, 100)), QColor(Qt::white));
		QVERIFY(QColor(image.pixel(160 + 6, 100)) != QColor(Qt::white));
	}
	
	void toolTest()
	{
		// The controller takes ownership of the map.
		auto* map = new Map;
		auto window = std::make_unique<MainWindow>();
		auto* editor = new MapEditorController(MapEditorController::MapEditor, map);
		window->setController(editor);
		window->resize(800, 600);
		window->show();
		auto* widget = editor->getMainWidget();
		auto const press = [&](const MapCoordF& pos) {
			QTest::mousePress(widget, Qt::LeftButton, Qt::NoModifier, widget->mapToViewport(pos).toPoint());
		};
		auto const release = [&](const MapCoordF& pos) {
			QTest::mouseRelease(widget, Qt::LeftButton, Qt::NoModifier, widget->mapToViewport(pos).toPoint());
		};
		auto const click = [&](const MapCoordF& pos) {
			press(pos);
			release(pos);
		};
		
		auto* bar = window->findChild<CourseBar*>();
		QVERIFY(bar);
		QVERIFY(!bar->isVisible());
		CourseSetting new_setting;
		QCOMPARE(int(new_setting.addCourse({})), 0);
		map->changeCourseSetting(new_setting);
		CourseView view;
		view.course = 0;
		map->setCourseView(view);
		QVERIFY(bar->isVisible());
		QCOMPARE(bar->tabBar()->count(), 2);
		QCOMPARE(bar->tabBar()->currentIndex(), 1);
		QTest::qWait(50);
		auto const sequence = [map]() { return map->courseSetting().courses.front().sequence; };
		
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceFinish));
		click({20, 20});
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceStart));
		click({-20, 0});
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceControl));
		click({0, 0});
		click({20, 0});
		click({20, 0});  // The same control is not repeated.
		click({0, 0});   // existing control
		QCOMPARE(sequence(), QStringLiteral("S1 31 32 31 F1"));
		QCOMPARE(int(map->courseSetting().controls.size()), 4);
		
		// Move a control
		press({20, 0});
		for (auto x : { 20, 18, 15, 10 })
		{
			QMouseEvent event(QEvent::MouseMove, widget->mapToViewport(MapCoordF(x, -10)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(widget, &event);
		}
		release({10, -10});
		QCOMPARE(int(map->courseSetting().controls.size()), 4);
		auto const moved = MapCoordF(map->courseSetting().findControl(QStringLiteral("32"))->position);
		QVERIFY2(moved.distanceTo(MapCoordF(10, -10)) < 0.5, qPrintable(QString::fromLatin1("%1 %2").arg(moved.x()).arg(moved.y())));
		map->undoManager().undo();
		QVERIFY(MapCoordF(map->courseSetting().findControl(QStringLiteral("32"))->position).distanceTo(MapCoordF(20, 0)) < 0.5);
		
		// Select and remove a control: It is kept for other courses.
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::Select));
		click({20, 0});
		QCOMPARE(map->courseView().selection, CourseView::ItemSelected);
		QCOMPARE(map->courseView().selected, 2);
		QTest::keyClick(widget, Qt::Key_Delete);
		QCOMPARE(sequence(), QStringLiteral("S1 31 31 F1"));
		QCOMPARE(int(map->courseSetting().controls.size()), 4);
		map->undoManager().undo();
		QCOMPARE(sequence(), QStringLiteral("S1 31 32 31 F1"));
		
		// Insert a control into the selected leg
		click({-10, 0});
		QCOMPARE(map->courseView().selection, CourseView::LegSelected);
		QCOMPARE(map->courseView().selected, 0);
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceControl));
		click({-10, 10});
		QCOMPARE(sequence(), QStringLiteral("S1 33 31 32 31 F1"));
		// Without a selection, the nearest leg is used.
		view = map->courseView();
		view.select(CourseView::NoSelection, -1);
		map->setCourseView(view);
		click({12, 12});
		QCOMPARE(sequence(), QStringLiteral("S1 33 31 32 31 34 F1"));
		
		// Bend a leg
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::Select));
		press({-15, 5});
		for (auto x : { -16, -17, -18, -20 })
		{
			QMouseEvent event(QEvent::MouseMove, widget->mapToViewport(MapCoordF(x, 10)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(widget, &event);
		}
		release({-20, 10});
		QCOMPARE(int(map->courseSetting().legs.size()), 1);
		QCOMPARE(map->courseSetting().legs.front().to, QStringLiteral("33"));
		QCOMPARE(int(map->courseSetting().legs.front().bends.size()), 1);
		
		// A second course uses the same controls, and is displayed by its tab.
		auto two_courses = map->courseSetting();
		two_courses.addCourse({});
		map->changeCourseSetting(two_courses);
		QCOMPARE(bar->tabBar()->count(), 3);
		bar->tabBar()->setCurrentIndex(2);
		QCOMPARE(map->courseView().course, 1);
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceControl));
		click({20, 0});
		click({0, 0});
		QCOMPARE(map->courseSetting().courses[1].sequence, QStringLiteral("S1 32 31 F1"));
		QCOMPARE(sequence(), QStringLiteral("S1 33 31 32 31 34 F1"));
		QCOMPARE(int(map->courseSetting().controls.size()), 6);
		
		// The first start is used by all courses.
		auto no_start = map->courseSetting();
		no_start.removeControl(QStringLiteral("S1"));
		map->changeCourseSetting(no_start);
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceStart));
		click({-20, 0});
		QCOMPARE(map->courseSetting().courses[1].sequence, QStringLiteral("S1 32 31 F1"));
		QCOMPARE(sequence(), QStringLiteral("S1 33 31 32 31 34 F1"));
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceControl));
		
		// A small movement while clicking doesn't matter.
		auto const num_controls = map->courseSetting().controls.size();
		press({-5, -20});
		for (auto x : { -5, -4, -2 })
		{
			QMouseEvent event(QEvent::MouseMove, widget->mapToViewport(MapCoordF(x, -20)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(widget, &event);
		}
		release({-2, -20});
		QCOMPARE(map->courseSetting().controls.size(), num_controls + 1);
		
		// Undo while dragging: The moved control doesn't exist anymore.
		press({-2, -20});
		for (auto x : { -2, 0, 5 })
		{
			QMouseEvent event(QEvent::MouseMove, widget->mapToViewport(MapCoordF(x, -20)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(widget, &event);
		}
		map->undoManager().undo();
		release({5, -20});
		QCOMPARE(map->courseSetting().controls.size(), num_controls);
		
		// All controls: new controls are not added to courses, deleting affects all courses.
		bar->tabBar()->setCurrentIndex(0);
		QCOMPARE(map->courseView().course, -1);
		click({30, 30});
		QCOMPARE(int(map->courseSetting().controls.size()), 7);
		QCOMPARE(map->courseSetting().unusedControls(), list("35"));
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::Select));
		click({20, 0});
		QTest::keyClick(widget, Qt::Key_Delete);
		QCOMPARE(sequence(), QStringLiteral("S1 33 31 31 34 F1"));
		QCOMPARE(map->courseSetting().courses[1].sequence, QStringLiteral("S1 31 F1"));
		bar->tabBar()->setCurrentIndex(1);
		
		// Other elements
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceSpecial, QStringLiteral("709")));
		click({-30, -10});
		click({-20, -10});
		click({-20, -20});
		QTest::keyClick(widget, Qt::Key_Return);
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceSpecial, QStringLiteral("713")));
		click({-30, 10});
		QCOMPARE(int(map->courseSetting().specials.size()), 2);
		QCOMPARE(int(map->courseSetting().specials[0].coords.size()), 3);
		QCOMPARE(map->courseSetting().specials[0].course, map->courseSetting().courses[0].name);
		
		editor->setTool(new CourseTool(editor, nullptr, CourseTool::PlaceDescription));
		click({-20, 20});
		QVERIFY(map->courseSetting().courses.front().has_description_position);
		QCOMPARE(map->getNumObjects(), 0);
		
		// The bar is only visible in course setting projects.
		map->changeCourseSetting({});
		QVERIFY(!bar->isVisible());
		map->undoManager().undo();
		QVERIFY(bar->isVisible());
	}
	
	void dialogTest()
	{
		CourseSetting setting;
		CourseEventDialog event_dialog(setting);
		event_dialog.findChild<QPlainTextEdit*>()->setPlainText(QStringLiteral("Long\n\n Short \nLong"));
		event_dialog.accept();
		setting = event_dialog.setting();
		QCOMPARE(int(setting.courses.size()), 3);
		QCOMPARE(setting.courses[1].name, QStringLiteral("Short"));
		QCOMPARE(setting.courses[2].name, QStringLiteral("Long 2"));
		
		CoursePropertiesDialog course_dialog(setting, 1);
		auto const edits = course_dialog.findChildren<QLineEdit*>();
		for (auto* edit : edits)
		{
			if (edit->text() == QLatin1String("Short"))
				edit->setText(QStringLiteral("Middle"));
		}
		course_dialog.accept();
		QCOMPARE(int(course_dialog.setting().courses.size()), 3);
		QCOMPARE(course_dialog.setting().courses[1].name, QStringLiteral("Middle"));
	}
	
	void widgetTest()
	{
		Map map;
		auto setting = makeSetting();
		setting.courses.front().sequence = QStringLiteral("S1 (31|32) 33/ 31 F1");
		map.setCourseSetting(setting);
		CourseWidget widget(map, {}, {});
		auto* table = widget.findChild<QTableWidget*>();
		QVERIFY(table);
		QCOMPARE(table->rowCount(), 2 + 5);
		
		// Rows: title, name, start, 31
		QCOMPARE(table->item(3, 1)->text(), QStringLiteral("31"));
		QVERIFY(!table->item(3, 3)->icon().isNull());
		widget.setDescription(QStringLiteral("31"), 1, QStringLiteral("1.10"));
		QCOMPARE(map.courseSetting().controls[1].description[1], QStringLiteral("1.10"));
		
		// Choose a symbol by clicking
		widget.resize(400, 600);
		widget.show();
		auto const position = table->visualItemRect(table->item(3, 4)).center();
		QTest::mouseClick(table->viewport(), Qt::LeftButton, {}, position);
		auto* list = widget.findChild<QListWidget*>();
		QVERIFY(list);
		QVERIFY(list->count() > 10);
		auto const symbol = list->item(3)->data(Qt::UserRole).toString();
		QVERIFY(!symbol.isEmpty());
		QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(3)).center());
		QCOMPARE(map.courseSetting().controls[1].description[2], symbol);
		QVERIFY(!table->item(3, 4)->icon().isNull());
		QCOMPARE(map.courseView().selection, CourseView::ControlSelected);
		QCOMPARE(map.courseView().selected, 1);
		
		// The finish has got only the type of the route, in any column.
		emit table->cellClicked(6, 5);
		auto const popups = widget.findChildren<QListWidget*>();
		QCOMPARE(popups.back()->count(), 4);
		QCOMPARE(popups.back()->item(1)->data(Qt::UserRole).toString(), QStringLiteral("14.1"));
		emit popups.back()->itemClicked(popups.back()->item(1));
		QCOMPARE(map.courseSetting().findControl(QStringLiteral("F1"))->description[0], QStringLiteral("14.1"));
		
		// Rename, valid and invalid
		table->item(3, 1)->setText(QStringLiteral("131"));
		QTest::qWait(10);
		QCOMPARE(map.courseSetting().courses.front().sequence, QStringLiteral("S1 (131|32) 33/ 131 F1"));
		auto const row = table->item(3, 1)->text() == QLatin1String("131") ? 3 : 5;
		table->item(row, 1)->setText(QStringLiteral("32"));
		QTest::qWait(10);
		QCOMPARE(table->item(row, 1)->text(), QStringLiteral("131"));
		
		// Select the course, variation and part
		auto const boxes = widget.findChildren<QComboBox*>();
		auto const find_box = [&boxes](const QString& text) -> QComboBox* {
			for (auto* box : boxes)
			{
				if (box->findText(text) >= 0)
					return box;
			}
			return nullptr;
		};
		CourseView view;
		view.course = 0;
		map.setCourseView(view);
		QCOMPARE(table->rowCount(), 2 + 5);
		QCOMPARE(table->item(1, 0)->text(), QStringLiteral("Long"));
		auto* variation_box = find_box(QStringLiteral("B"));
		QVERIFY(variation_box);
		variation_box->setCurrentIndex(1);
		QCOMPARE(map.courseView().variation, 1);
		auto* part_box = find_box(QStringLiteral("Part 2"));
		QVERIFY(part_box);
		part_box->setCurrentIndex(2);
		QCOMPARE(map.courseView().part, 1);
		QCOMPARE(map.courseView().variation, 1);
		
		QCOMPARE(MapCourseFeature::pdfNames(map), QStringList({ QStringLiteral("Long A-1.pdf"), QStringLiteral("Long A-2.pdf"), QStringLiteral("Long B-1.pdf"), QStringLiteral("Long B-2.pdf") }));
	}
	
	void pdfTest()
	{
#ifdef QT_PRINTSUPPORT_LIB
		Map map;
		map.setCourseSetting(makeSetting());
		QTemporaryDir dir;
		QString error;
		auto const files = MapCourseFeature::exportPdfs(map, nullptr, dir.path(), {}, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(files.size(), 1);
		QFile file(files.front());
		QVERIFY(file.open(QIODevice::ReadOnly));
		QVERIFY(file.readAll().startsWith("%PDF"));
		QCOMPARE(map.courseView().course, -1);
		
		auto config = map.printerConfig();
		config.print_area = QRectF(-100, -100, 200, 200);
		map.setPrinterConfig(config);
		QVERIFY(!MapCourseFeature::exceedsPrintArea(map));
		config.print_area = QRectF(-100, -100, 120, 200);
		map.setPrinterConfig(config);
		QVERIFY(MapCourseFeature::exceedsPrintArea(map));
#endif
	}
	
	void descriptionPdfTest()
	{
#ifdef QT_PRINTSUPPORT_LIB
		Map map;
		auto setting = makeSetting();
		setting.courses.front().sequence = QStringLiteral("S1 (31|32) 33 F1");
		map.setCourseSetting(setting);
		auto const sheets = CourseDescriptionDialog::sheets(map);
		QCOMPARE(int(sheets.size()), 3);
		QCOMPARE(sheets.back().course, -1);
		QTemporaryDir dir;
		auto const path = qEnvironmentVariable("DESCRIPTION_PDF_FILE", dir.filePath(QStringLiteral("descriptions.pdf")));
		QVERIFY(CourseDescriptionDialog::savePdf(map, sheets, 6.0, true, path));
		QFile file(path);
		QVERIFY(file.open(QIODevice::ReadOnly));
		auto const data = file.readAll();
		QVERIFY(data.startsWith("%PDF"));
		QVERIFY(data.contains("/Count 3"));
		QVERIFY(!CourseDescriptionDialog::savePdf(map, {}, 6.0, true, dir.filePath(QStringLiteral("empty.pdf"))));
#endif
	}
	
	void exportTest()
	{
		Map map;
		CourseDataExport course_export(map);
		QVERIFY(!course_export.check().isEmpty());
		
		auto setting = makeSetting();
		setting.courses.front().sequence = QStringLiteral("S1 31 (32|33) F1");
		setting.courses.front().classes = QStringLiteral("H21, D21");
		setting.courses.front().num_teams = 2;
		setting.courses.front().num_runners = 2;
		map.setCourseSetting(setting);
		QVERIFY2(course_export.check().isEmpty(), qPrintable(course_export.check()));
		
		QBuffer buffer;
		buffer.open(QIODevice::WriteOnly);
		QVERIFY(course_export.writeIofXml(buffer));
		auto const xml = buffer.data();
		QCOMPARE(xml.count("<Course>"), 2);
		QCOMPARE(xml.count("<Name>Long A</Name>"), 1);
		QCOMPARE(xml.count("<CourseFamily>Long</CourseFamily>"), 2 + 4 + 2);
		QCOMPARE(xml.count("<TeamCourseAssignment>"), 2);
		QCOMPARE(xml.count("<ClassCourseAssignment>"), 2);
		QCOMPARE(xml.count("<Climb>55</Climb>"), 2);
		if (qEnvironmentVariableIsSet("COURSE_XML_FILE"))
		{
			QFile file(qEnvironmentVariable("COURSE_XML_FILE"));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(xml);
		}
		
		auto const statistics = course_export.statistics();
		QCOMPARE(int(statistics.size()), 2);
		QCOMPARE(statistics.front().num_controls, 2);
		auto const usage = course_export.controlUsage();
		QCOMPARE(usage.size(), setting.controls.size());
		QCOMPARE(usage[1].courses, list("Long"));
		
		setting.courses.front().sequence = QStringLiteral("S1 31 77 F1");
		map.setCourseSetting(setting);
		QVERIFY(course_export.check().contains(QStringLiteral("77")));
		QVERIFY(!course_export.writeIofXml(buffer));
	}
};


/*
 * We don't need a real GUI window.
 */
namespace {
#ifdef Q_OS_WIN
	// The offscreen platform doesn't find the system's fonts.
	auto Q_DECL_UNUSED fontdir_selected = qEnvironmentVariableIsSet("QT_QPA_FONTDIR") || qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");  // clazy:exclude=non-pod-global-static
#endif
	auto Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "offscreen");  // clazy:exclude=non-pod-global-static
}

QTEST_MAIN(CourseSettingTest)
#include "course_setting_t.moc"
