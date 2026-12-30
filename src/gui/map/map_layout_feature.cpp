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

#include "map_layout_feature.h"

#include <utility>

#include <Qt>
#include <QtGlobal>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QRectF>
#include <QSpinBox>
#include <QVariant>

#include "core/map.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/map_view.h"
#include "core/objects/layout_elements.h"
#include "core/objects/object.h"
#include "core/symbols/symbol.h"
#include "core/symbols/text_symbol.h"
#include "gui/main_window.h"
#include "gui/util_gui.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_widget.h"
#include "undo/object_undo.h"
#include "util/qr_code.h"


namespace OpenOrienteering {

namespace {

/// A dialog with a form, and buttons for OK and Cancel
class FormDialog : public QDialog
{
public:
	FormDialog(QWidget* parent, const QString& title)
	: QDialog(parent, Qt::WindowSystemMenuHint | Qt::WindowTitleHint)
	{
		setWindowTitle(title);
		form = new QFormLayout(this);
	}
	
	bool run()
	{
		auto* button_box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
		connect(button_box, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);
		form->addRow(button_box);
		return exec() == QDialog::Accepted;
	}
	
	QFormLayout* form;
};

}  // namespace


MapLayoutFeature::MapLayoutFeature(MapEditorController& controller)
: QObject{nullptr}
, controller{controller}
{
	scale_bar_action = new QAction(tr("Scale bar..."), this);
	connect(scale_bar_action, &QAction::triggered, this, &MapLayoutFeature::insertScaleBar);
	legend_action = new QAction(tr("Legend..."), this);
	connect(legend_action, &QAction::triggered, this, &MapLayoutFeature::insertLegend);
	qr_code_action = new QAction(tr("QR code..."), this);
	connect(qr_code_action, &QAction::triggered, this, &MapLayoutFeature::insertQrCode);
}


MapLayoutFeature::~MapLayoutFeature() = default;


void MapLayoutFeature::addActions(QMenu& menu)
{
	menu.addAction(scale_bar_action);
	menu.addAction(legend_action);
	menu.addAction(qr_code_action);
}


// static
void MapLayoutFeature::insert(MapEditorController& controller, std::vector<std::unique_ptr<Object>> objects)
{
	if (objects.empty())
		return;
	
	auto* map = controller.getMap();
	auto* undo_step = new DeleteObjectsUndoStep(map);
	map->clearObjectSelection(false);
	auto index = map->getCurrentPart()->getNumObjects();
	for (auto& item : objects)
	{
		auto* object = item.release();
		map->addObject(object);
		undo_step->addObject(index++);
		map->addObjectToSelection(object, false);
	}
	map->setObjectsDirty();
	map->push(undo_step);
	map->emitSelectionChanged();
}


QComboBox* MapLayoutFeature::makeSymbolBox(int types) const
{
	auto* box = new QComboBox();
	auto const* map = controller.getMap();
	for (int i = 0; i < map->getNumSymbols(); ++i)
	{
		auto const* symbol = map->getSymbol(i);
		if ((symbol->getType() & types) && !symbol->isHidden())
			box->addItem(symbol->getNumberAndPlainTextName(), i);
	}
	return box;
}


const Symbol* MapLayoutFeature::selectedSymbol(const QComboBox* box) const
{
	return controller.getMap()->getSymbol(box->currentData().toInt());
}


MapCoordF MapLayoutFeature::viewCenter() const
{
	return MapCoordF(controller.getMainWidget()->getMapView()->center());
}


bool MapLayoutFeature::requireSymbols(int types)
{
	auto const* map = controller.getMap();
	for (auto type : { Symbol::Line, Symbol::Area, Symbol::Text })
	{
		if (!(types & type))
			continue;
		auto found = false;
		for (int i = 0; i < map->getNumSymbols() && !found; ++i)
			found = map->getSymbol(i)->getType() == type && !map->getSymbol(i)->isHidden();
		if (!found)
		{
			auto const message = type == Symbol::Line ? tr("The map needs a line symbol for this element.")
			                     : type == Symbol::Area ? tr("The map needs an area symbol for this element.")
			                     : tr("The map needs a text symbol for this element.");
			QMessageBox::warning(controller.getWindow(), tr("Error"), message);
			return false;
		}
	}
	return true;
}


void MapLayoutFeature::insertScaleBar()
{
	if (!requireSymbols(Symbol::Line | Symbol::Text))
		return;
	
	constexpr auto default_sections = 4;
	auto const scale = controller.getMap()->getScaleDenominator();
	FormDialog dialog(controller.getWindow(), tr("Insert scale bar"));
	auto* sections_edit = new QSpinBox();
	sections_edit->setRange(1, 20);
	sections_edit->setValue(default_sections);
	auto* length_edit = Util::SpinBox::create(1, 0.1, 100000.0, tr("m", "meters"), 10);
	length_edit->setValue(LayoutElements::scaleBarSection(scale, default_sections, 50));
	auto* line_box = makeSymbolBox(Symbol::Line);
	auto* text_box = makeSymbolBox(Symbol::Text);
	dialog.form->addRow(tr("Number of sections:"), sections_edit);
	dialog.form->addRow(tr("Length of a section:"), length_edit);
	dialog.form->addRow(tr("Line symbol:"), line_box);
	dialog.form->addRow(tr("Text symbol:"), text_box);
	if (!dialog.run())
		return;
	
	auto const width = 1000 * length_edit->value() * sections_edit->value() / scale;
	insert(controller, LayoutElements::makeScaleBar(
	           scale, viewCenter() - MapCoordF(0.5 * width, 0),
	           length_edit->value(), sections_edit->value(),
	           *selectedSymbol(line_box), *selectedSymbol(text_box)->asText()));
}


void MapLayoutFeature::insertLegend()
{
	if (!requireSymbols(Symbol::Text))
		return;
	auto const symbols = LayoutElements::legendSymbols(*controller.getMap());
	if (symbols.empty())
	{
		QMessageBox::warning(controller.getWindow(), tr("Error"), tr("There are no objects in the map."));
		return;
	}
	
	FormDialog dialog(controller.getWindow(), tr("Insert legend"));
	auto* columns_edit = new QSpinBox();
	columns_edit->setRange(1, 10);
	auto* text_box = makeSymbolBox(Symbol::Text);
	dialog.form->addRow(tr("Number of columns:"), columns_edit);
	dialog.form->addRow(tr("Text symbol:"), text_box);
	if (!dialog.run())
		return;
	
	insert(controller, LayoutElements::makeLegend(
	           *controller.getMap(), symbols, viewCenter(),
	           columns_edit->value(), *selectedSymbol(text_box)->asText()));
}


void MapLayoutFeature::insertQrCode()
{
	if (!requireSymbols(Symbol::Area))
		return;
	
	FormDialog dialog(controller.getWindow(), tr("Insert QR code"));
	auto* text_edit = new QLineEdit();
	text_edit->setPlaceholderText(QStringLiteral("https://"));
	text_edit->setMinimumWidth(300);
	auto* width_edit = Util::SpinBox::create(1, 5.0, 200.0, tr("mm", "millimeters"), 1);
	width_edit->setValue(20);
	auto* symbol_box = makeSymbolBox(Symbol::Area);
	dialog.form->addRow(tr("Text or web address:"), text_edit);
	dialog.form->addRow(tr("Width:"), width_edit);
	dialog.form->addRow(tr("Area symbol (dark):"), symbol_box);
	if (!dialog.run())
		return;
	
	auto const width = width_edit->value();
	auto objects = LayoutElements::makeQrCode(
	                   text_edit->text().trimmed().toUtf8(),
	                   viewCenter() - MapCoordF(0.5 * width, 0.5 * width),
	                   width, *selectedSymbol(symbol_box));
	if (objects.empty())
	{
		QMessageBox::warning(controller.getWindow(), tr("Error"),
		                     tr("The text must have between 1 and %1 characters.").arg(QrCode::max_length));
		return;
	}
	insert(controller, std::move(objects));
}


}  // namespace OpenOrienteering
