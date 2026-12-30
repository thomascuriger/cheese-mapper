/*
 *    Copyright 2012, 2013 Thomas Schöps
 *    Copyright 2015-2020, 2025 Kai Pastor
 *    Copyright 2025 Matthias Kühlewein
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


#include "tools_t.h"

#include <Qt>
#include <QtGlobal>
#include <QtTest>
#include <QApplication>
#include <QEvent>
#include <QMouseEvent>
#include <QPoint>
#include <QBuffer>
#include <QFile>
#include <QPointF>
#include <QSettings>
#include <QString>

#include "core/map.h"
#include "core/map_color.h"
#include "core/file_backup.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/objects/object.h"
#include "core/objects/object_checks.h"
#include "core/objects/object_query.h"
#include "core/symbols/line_symbol.h"
#include "core/symbols/point_symbol.h"
#include "global.h"
#include "settings.h"
#include "gui/main_window.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_check_feature.h"
#include "gui/map/map_find_feature.h"
#include "gui/map/map_widget.h"
#include "templates/paint_on_template_feature.h"
#include "templates/template.h"
#include "tools/draw_line_and_area_tool.h"
#include "tools/edit_line_tool.h"
#include "tools/edit_point_tool.h"
#include "tools/edit_tool.h"
#include "undo/undo_manager.h"

using namespace OpenOrienteering;


/// Creates a test map and provides pointers to specific map elements.
/// NOTE: delete the map manually in case its ownership is not transferred to a MapEditorController or similar!
struct TestMap
{
	Map* map;
	
	LineSymbol* line_symbol;
	PathObject* line_object;
	
	TestMap();
	~TestMap();
};


/// Creates a test map editor and provides related pointers.
struct TestMapEditor
{
	MainWindow* window;
	MapEditorController* editor;
	MapWidget* map_widget;
	
	TestMapEditor(Map* map);
	TestMapEditor(const TestMapEditor&) = delete;
	TestMapEditor& operator=(const TestMapEditor&) = delete;
	~TestMapEditor();
	
	void simulateClick(const QPoint& pos);
	void simulateClick(const QPointF& pos);
	void simulateDrag(const QPoint& start_pos, const QPoint& end_pos);
	void simulateDrag(const QPointF& start_pos, const QPointF& end_pos);
};


// ### TestMap ###

TestMap::TestMap()
{
	MapCoord coord;
	
	map = new Map();
	
	auto black = new MapColor();
	black->setCmyk(MapColorCmyk(0.0f, 0.0f, 0.0f, 1.0f));
	black->setOpacity(1.0f);
	black->setName(QString::fromLatin1("black"));
	map->addColor(black, 0);
	
	line_symbol = new LineSymbol();
	line_symbol->setLineWidth(1);
	line_symbol->setColor(black);
	map->addSymbol(line_symbol, 0);
	
	line_object = new PathObject(line_symbol);
	line_object->addCoordinate(MapCoord(10, 10));
	coord = MapCoord(20, 10);
	coord.setCurveStart(true);
	line_object->addCoordinate(coord);
	line_object->addCoordinate(MapCoord(20, 20));
	line_object->addCoordinate(MapCoord(30, 20));
	line_object->addCoordinate(MapCoord(30, 10));
	map->addObject(line_object);
	
	// TODO: fill map with more content as needed
}

TestMap::~TestMap() = default;


// ### TestMapEditor ###

TestMapEditor::TestMapEditor(Map* map)
{
	window = new MainWindow();
	editor = new MapEditorController(MapEditorController::MapEditor, map);
	window->setController(editor);
	map_widget = editor->getMainWidget();
}

TestMapEditor::~TestMapEditor()
{
	// The window may still be referred to by tools which are scheduled for
	// deleteLater(), so we need to postpone the window deletion, too.
	window->deleteLater();
}

void TestMapEditor::simulateClick(const QPoint& pos)
{
	QTest::mouseClick(map_widget, Qt::LeftButton, {}, pos);
}

void TestMapEditor::simulateClick(const QPointF& pos)
{
	simulateClick(pos.toPoint());
}

void TestMapEditor::simulateDrag(const QPoint& start_pos, const QPoint& end_pos)
{
	QTest::mousePress(map_widget, Qt::LeftButton, {}, start_pos);
	
	// NOTE: the implementation of QTest::mouseMove() does not seem to work (tries to set the real cursor position ...)
	//QTest::mouseMove(map_widget, end_pos);
	// Use manual workaround instead which sends an event directly:
	QMouseEvent event(QEvent::MouseMove, end_pos, map_widget->mapToGlobal(end_pos), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
	QApplication::sendEvent(map_widget, &event);
	
	QTest::mouseRelease(map_widget, Qt::LeftButton, {}, end_pos);
}

void TestMapEditor::simulateDrag(const QPointF& start_pos, const QPointF& end_pos)
{
	simulateDrag(start_pos.toPoint(), end_pos.toPoint());
}


// ### ToolsTest ###

void ToolsTest::initTestCase()
{
	// Don't touch the user's settings.
	QVERIFY(settings_dir.isValid());
	QCoreApplication::setOrganizationName(QStringLiteral("OpenOrienteering.org"));
	QCoreApplication::setApplicationName(QStringLiteral("ToolsTest"));
	QSettings::setDefaultFormat(QSettings::IniFormat);
	QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_dir.path());
	
	Q_INIT_RESOURCE(resources);
	doStaticInitializations();
}


void ToolsTest::editTool()
{
	// Initialization
	TestMap map;
	TestMapEditor editor(map.map);
	EditTool* tool = new EditPointTool(editor.editor, nullptr);	// TODO: Refactor EditTool: MapEditorController and SymbolWidget pointers could be unnecessary
	editor.editor->setTool(tool);
	
	// Move the first coordinate of the line object
	const MapWidget* map_widget = editor.map_widget;
	const PathObject* object = map.line_object;
	
	QPointF drag_start_pos = map_widget->mapToViewport(object->getCoordinate(0));
	QPointF drag_end_pos = drag_start_pos + QPointF(0, -50);
	
	// Clear selection.
	map.map->clearObjectSelection(false);
	QVERIFY(map.map->selectedObjects().empty());
	
	// Click to select the object
	editor.simulateClick(drag_start_pos);
	QCOMPARE(map.map->getFirstSelectedObject(), object);
	
	// Drag the coordinate to the new position
	editor.simulateDrag(drag_start_pos, drag_end_pos);
	
	// Check position deviation
	QPointF difference = map_widget->mapToViewport(object->getCoordinate(0)) - drag_end_pos;
	QCOMPARE(qMax(qAbs(difference.x()), 0.1), 0.1);
	QCOMPARE(qMax(qAbs(difference.y()), 0.1), 0.1);
	
	// Cleanup
	editor.editor->setTool(nullptr);
}



void ToolsTest::visibleGeometry()
{
	auto const laptop = QRect(0, 0, 1536, 912);
	auto const monitor = QRect(1536, -200, 1920, 1040);
	auto const on_laptop = QRect(100, 50, 1000, 700);
	auto const on_monitor = QRect(1960, -58, 1478, 749);
	
	// Visible windows are not changed.
	QCOMPARE(MainWindow::visibleGeometry(on_laptop, {laptop}), on_laptop);
	QCOMPARE(MainWindow::visibleGeometry(on_monitor, {laptop, monitor}), on_monitor);
	QCOMPARE(MainWindow::visibleGeometry({1400, 100, 500, 500}, {laptop, monitor}), QRect(1400, 100, 500, 500));
	QCOMPARE(MainWindow::visibleGeometry({-7, 0, 782, 919}, {laptop}), QRect(-7, 0, 782, 919));  // docked at the side
	
	// The monitor was removed.
	QCOMPARE(MainWindow::visibleGeometry(on_monitor, {laptop}), QRect(58, 0, 1478, 749));
	// Too large
	QCOMPARE(MainWindow::visibleGeometry({47, 78, 1830, 889}, {laptop}), QRect(0, 23, 1536, 889));
	QCOMPARE(MainWindow::visibleGeometry(on_monitor, {}), on_monitor);
}


void ToolsTest::paintOnTemplateFeature()
{
	// Designed for images of 100 mm at 10 pixel per mm.
	QCOMPARE(PaintOnTemplateFeature::alignmentBase(20000), 200);
	QCOMPARE(PaintOnTemplateFeature::alignmentBase(15000), 100);
	QCOMPARE(PaintOnTemplateFeature::alignmentBase(10000), 100);
	QCOMPARE(PaintOnTemplateFeature::alignmentBase(7500) , 100);
	QCOMPARE(PaintOnTemplateFeature::alignmentBase(5000) , 50);
	QCOMPARE(PaintOnTemplateFeature::alignmentBase(4000) , 50);
	QCOMPARE(PaintOnTemplateFeature::alignmentBase(1000) , 10);
	
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(-347,  10), -350);
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(-347,  20), -340);
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(-347,  50), -350);
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(-347, 100), -300);
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(347,  10), 350);
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(347,  20), 340);
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(347,  50), 350);
	QCOMPARE(PaintOnTemplateFeature::roundToMultiple(347, 100), 300);
}


void ToolsTest::testFindObjects()
{
	auto* map = new Map;
	{
		auto* normal_point_symbol = new PointSymbol();
		map->addSymbol(normal_point_symbol, 0);
		
		auto* hidden_point_symbol = new PointSymbol();
		hidden_point_symbol->setHidden(true);
		map->addSymbol(hidden_point_symbol, 1);
		
		auto* protected_point_symbol = new PointSymbol();
		protected_point_symbol->setProtected(true);
		map->addSymbol(protected_point_symbol, 2);
		
		auto add_object = [map](Symbol* symbol, const char* label) {
			auto* object = new PointObject(symbol);
			object->setTag(QLatin1String("match"), QLatin1String(label));
			map->addObject(object);
		};
		add_object(normal_point_symbol, "yes");     // expected match
		add_object(normal_point_symbol, "no");
		add_object(normal_point_symbol, "yes");     // expected match
		add_object(hidden_point_symbol, "yes");
		add_object(normal_point_symbol, "yes");     // expected match
		add_object(protected_point_symbol, "yes");
	}
	
	TestMapEditor editor(map);  // taking ownership
	
	ObjectQuery query {QLatin1String("match"), ObjectQuery::OperatorIs, QLatin1String("yes")};
	QVERIFY(query);
	
	MapFindFeature::findAllMatchingObjects(*editor.editor, query);
	QCOMPARE(map->getNumSelectedObjects(), 3);
	
	MapFindFeature::findNextMatchingObject(*editor.editor, query);
	QCOMPARE(map->getNumSelectedObjects(), 1);
	auto* first_match = map->getFirstSelectedObject();
	
	MapFindFeature::findNextMatchingObject(*editor.editor, query);
	QCOMPARE(map->getNumSelectedObjects(), 1);
	QVERIFY(map->getFirstSelectedObject() != first_match);
	
	MapFindFeature::findNextMatchingObject(*editor.editor, query);
	QCOMPARE(map->getNumSelectedObjects(), 1);
	QVERIFY(map->getFirstSelectedObject() != first_match);
	
	MapFindFeature::findNextMatchingObject(*editor.editor, query);
	QCOMPARE(map->getNumSelectedObjects(), 1);
	QVERIFY(map->getFirstSelectedObject() == first_match);
}


void ToolsTest::sharedBorders_data()
{
	QTest::addColumn<bool>("enabled");
	QTest::addColumn<bool>("line_tool");
	
	QTest::newRow("points, enabled")  << true  << false;
	QTest::newRow("points, disabled") << false << false;
	QTest::newRow("lines, enabled")   << true  << true;
	QTest::newRow("lines, disabled")  << false << true;
}

void ToolsTest::sharedBorders()
{
	QFETCH(bool, enabled);
	QFETCH(bool, line_tool);
	
	auto& settings = Settings::getInstance();
	settings.setSetting(Settings::EditTool_MoveCongruentPoints, enabled);
	
	TestMap map;
	map.map->deleteObject(map.line_object);
	auto* first = new PathObject(map.line_symbol, { {0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0} });
	auto* second = new PathObject(map.line_symbol, { {20.0, 10.0}, {10.0, 10.0}, {10.0, 0.0} });
	map.map->addObject(first);
	map.map->addObject(second);
	TestMapEditor editor(map.map);
	EditTool* tool = nullptr;
	if (line_tool)
		tool = new EditLineTool(editor.editor, nullptr);
	else
		tool = new EditPointTool(editor.editor, nullptr);
	editor.editor->setTool(tool);
	
	// Only one object is selected.
	map.map->clearObjectSelection(false);
	map.map->addObjectToSelection(first, true);
	
	auto const start = editor.map_widget->mapToViewport(line_tool ? MapCoordF(10.0, 5.0) : MapCoordF(10.0, 0.0));
	editor.simulateDrag(start, start + QPointF(50, 0));
	
	QVERIFY(first->getCoordinate(1).x() > 10.5);
	QCOMPARE(first->getCoordinate(0), MapCoord(0.0, 0.0));
	if (enabled)
	{
		QCOMPARE(MapCoordF(second->getCoordinate(2)), MapCoordF(first->getCoordinate(1)));
		QCOMPARE(MapCoordF(second->getCoordinate(1)), MapCoordF(first->getCoordinate(2)));
	}
	else
	{
		QCOMPARE(second->getCoordinate(2).x(), 10.0);
	}
	QCOMPARE(second->getCoordinate(0), MapCoord(20.0, 10.0));
	QCOMPARE(map.map->getNumSelectedObjects(), 1);
	
	// A single undo step resets both objects.
	map.map->undoManager().undo();
	map.map->applyOnAllObjects([](const Object* object) {
		QCOMPARE(object->asPath()->getCoordinate(object->asPath()->getCoordinate(0).x() > 0 ? 2 : 1).x(), 10.0);
	});
	
	editor.editor->setTool(nullptr);
	settings.remove(Settings::EditTool_MoveCongruentPoints);
}


void ToolsTest::mirrorAndMoveParallel()
{
	TestMap map;
	map.map->deleteObject(map.line_object);
	auto* line = new PathObject(map.line_symbol, { {0.0, 0.0}, {10.0, 0.0}, {10.0, 4.0} });
	map.map->addObject(line);
	TestMapEditor editor(map.map);
	map.map->clearObjectSelection(false);
	map.map->addObjectToSelection(line, true);
	
	editor.editor->mirrorObjects(Qt::Vertical);
	QCOMPARE(MapCoordF(line->getCoordinate(0)), MapCoordF(10.0, 0.0));
	QCOMPARE(MapCoordF(line->getCoordinate(2)), MapCoordF(0.0, 4.0));
	map.map->undoManager().undo();
	QCOMPARE(map.map->getNumObjects(), 1);
	auto* restored = map.map->getCurrentPart()->getObject(0)->asPath();
	QCOMPARE(MapCoordF(restored->getCoordinate(2)), MapCoordF(10.0, 4.0));
	
	map.map->clearObjectSelection(false);
	map.map->addObjectToSelection(restored, true);
	QCOMPARE(editor.editor->moveParallel(1.0, true), 1);
	QCOMPARE(map.map->getNumObjects(), 2);
	QCOMPARE(map.map->getNumSelectedObjects(), 1);
	QCOMPARE(map.map->getFirstSelectedObject()->asPath()->getCoordinate(0).y(), 1.0);
	QCOMPARE(restored->getCoordinate(0).y(), 0.0);
	map.map->undoManager().undo();
	QCOMPARE(map.map->getNumObjects(), 1);
	
	map.map->clearObjectSelection(false);
	map.map->addObjectToSelection(restored, true);
	QCOMPARE(editor.editor->moveParallel(1.0, false), 1);
	QCOMPARE(map.map->getNumObjects(), 1);
	QCOMPARE(restored->getCoordinate(0).y(), 1.0);
}


void ToolsTest::checkMap()
{
	TestMap map;
	map.map->addObject(map.line_object->duplicate());
	TestMapEditor editor(map.map);
	
	ObjectCheckOptions options;
	QCOMPARE(MapCheckFeature::fixProblems(*editor.editor, options), 1);
	QCOMPARE(map.map->getNumObjects(), 1);
	QCOMPARE(MapCheckFeature::fixProblems(*editor.editor, options), 0);
	map.map->undoManager().undo();
	QCOMPARE(map.map->getNumObjects(), 2);
}


void ToolsTest::legibilityHalo()
{
	LineSymbol symbol;
	symbol.setLineWidth(1.0);
	PathObject path(&symbol, { {0.0, 0.0}, {10.0, 0.0} });
	path.update();
	
	// Half of the line width, and the gap
	auto const bounds = DrawLineAndAreaTool::legibilityHalo(path, symbol, 0.5).boundingRect();
	QVERIFY(qAbs(bounds.top() + 1.0) < 0.05);
	QVERIFY(qAbs(bounds.bottom() - 1.0) < 0.05);
	QVERIFY(qAbs(bounds.left() + 1.0) < 0.05);
	QVERIFY(qAbs(bounds.right() - 11.0) < 0.05);
}


void ToolsTest::favoriteTemplates()
{
	Map map;
	for (auto const favorite : { true, false })
	{
		auto temp = Template::templateForPath(QStringLiteral("missing.png"), &map);
		QVERIFY(bool(temp));
		QVERIFY(!temp->isFavorite());
		temp->setFavorite(favorite);
		map.addTemplate(-1, std::move(temp));
	}
	
	QBuffer buffer;
	buffer.open(QIODevice::WriteOnly);
	QVERIFY(map.exportToIODevice(buffer));
	QBuffer input;
	input.setData(buffer.data());
	input.open(QIODevice::ReadOnly);
	Map loaded;
	QVERIFY(loaded.importFromIODevice(input));
	QCOMPARE(loaded.getNumTemplates(), 2);
	QCOMPARE(loaded.getTemplate(0)->isFavorite(), map.getTemplate(0)->isFavorite());
	QCOMPARE(loaded.getTemplate(1)->isFavorite(), map.getTemplate(1)->isFavorite());
	QVERIFY(loaded.getTemplate(0)->isFavorite() != loaded.getTemplate(1)->isFavorite());
}


void ToolsTest::fileBackup()
{
	QTemporaryDir dir;
	auto const path = dir.filePath(QStringLiteral("map.omap"));
	for (auto const* content : { "first", "second" })
	{
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(content);
		file.close();
		QVERIFY(createBackup(path));
		QFile backup(backupPath(path));
		QVERIFY(backup.open(QIODevice::ReadOnly));
		QCOMPARE(backup.readAll(), QByteArray(content));
	}
	QVERIFY(!createBackup(dir.filePath(QStringLiteral("missing.omap"))));
}


/*
 * We select a non-standard QPA because we don't need a real GUI window.
 */
namespace  {
	auto const Q_DECL_UNUSED qpa_selected = qputenv("QT_QPA_PLATFORM", "offscreen");  // clazy:exclude=non-pod-global-static
}


QTEST_MAIN(ToolsTest)
