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

#include "map_compare_feature.h"

#include <cstddef>
#include <utility>

#include <Qt>
#include <QtGlobal>
#include <QAbstractButton>
#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLatin1String>
#include <QList>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVariant>
#include <QVBoxLayout>

#include "core/map.h"
#include "core/map_part.h"
#include "core/objects/object.h"
#include "core/symbols/symbol.h"
#include "fileformats/file_format.h"
#include "fileformats/file_format_registry.h"
#include "fileformats/file_import_export.h"
#include "gui/file_dialog.h"
#include "gui/main_window.h"
#include "gui/map/map_editor.h"
#include "gui/map/map_widget.h"
#include "undo/undo.h"


namespace OpenOrienteering {


MapCompareFeature::MapCompareFeature(MapEditorController& controller)
: QObject{nullptr}
, controller{controller}
{
	compare_action = new QAction(tr("Compare with another map..."), this);
	compare_action->setMenuRole(QAction::NoRole);
	compare_action->setStatusTip(tr("List the objects which are different in another version of the map."));
	connect(compare_action, &QAction::triggered, this, &MapCompareFeature::compare);
	
	merge_action = new QAction(tr("Merge changes..."), this);
	merge_action->setMenuRole(QAction::NoRole);
	merge_action->setStatusTip(tr("Take over the changes from another copy of the map."));
	connect(merge_action, &QAction::triggered, this, &MapCompareFeature::merge);
}


MapCompareFeature::~MapCompareFeature()
{
	if (dialog)
	{
		dialog->hide();
		dialog->deleteLater();
	}
}


// static
void MapCompareFeature::apply(MapEditorController& controller, const Map& other, const std::vector<MapDifference>& differences)
{
	auto* map = controller.getMap();
	auto undo_step = applyDifferences(*map, other, differences);
	if (undo_step)
		map->push(undo_step.release());
	map->emitSelectionChanged();
}


std::unique_ptr<Map> MapCompareFeature::openMap(const QString& title)
{
	QStringList patterns;
	for (auto const* format : FileFormats.formats())
	{
		if (format->supportsReading() && format->fileType() == FileFormat::MapFile)
		{
			for (auto const& extension : format->fileExtensions())
				patterns.push_back(QLatin1String("*.") + extension);
		}
	}
	patterns.removeDuplicates();
	
	auto* window = controller.getWindow();
	auto const current_path = window->currentPath();
	auto const path = FileDialog::getOpenFileName(
	                      window, title,
	                      current_path.isEmpty() ? QDir::homePath() : QFileInfo(current_path).absolutePath(),
	                      tr("Maps") + QLatin1String(" (") + patterns.join(QLatin1Char(' ')) + QLatin1String(");;") + tr("All files (*.*)"));
	if (path.isEmpty())
		return {};
	return loadMap(path);
}


std::unique_ptr<Map> MapCompareFeature::loadMap(const QString& path)
{
	auto* window = controller.getWindow();
	auto map = std::make_unique<Map>();
	if (!map->loadFrom(path))
	{
		QMessageBox::warning(window, tr("Error"), tr("Cannot open file:\n%1").arg(path));
		return {};
	}
	if (!haveSameCoordinates(*controller.getMap(), *map))
	{
		QMessageBox::warning(window, tr("Error"), tr("The maps can't be compared because scale or georeferencing are different."));
		return {};
	}
	return map;
}


void MapCompareFeature::compare()
{
	auto map = openMap(tr("Open the other version of the map"));
	if (!map)
		return;
	
	other_map = std::move(map);
	showDialog(tr("Compare maps"));
	addItems(compareMaps(*controller.getMap(), *other_map), false);
	summary->setText(differences.empty()
	                 ? tr("There are no differences.")
	                 : tr("%n difference(s). Select the changes to be taken over from the other map.", nullptr, int(differences.size())));
	apply_button->setEnabled(!differences.empty());
}


void MapCompareFeature::merge()
{
	auto base = openMap(tr("Open the common original version of the maps"));
	if (!base)
		return;
	auto map = openMap(tr("Open the changed copy of the map"));
	if (map)
		mergeMaps(*base, std::move(map));
}


void MapCompareFeature::mergeFile(const QString& base_path, const QString& path)
{
	auto const base = base_path.isEmpty() ? openMap(tr("Open the common original version of the maps")) : loadMap(base_path);
	if (!base)
		return;
	auto map = loadMap(path);
	if (map)
		mergeMaps(*base, std::move(map));
}


void MapCompareFeature::mergeMaps(const Map& base, std::unique_ptr<Map> map)
{
	other_map = std::move(map);
	auto const result = mergeChanges(*controller.getMap(), base, *other_map);
	showDialog(tr("Merge changes"));
	addItems(result.changes, false);
	addItems(result.conflicts, true);
	auto text = differences.empty()
	            ? tr("There are no differences.")
	            : tr("%n change(s) to be taken over.", nullptr, int(result.changes.size()));
	if (!result.conflicts.empty())
		text += QLatin1Char('\n') + tr("%n object(s) were changed in both maps. Select them only if the other map's version shall replace the current one.", nullptr, int(result.conflicts.size()));
	summary->setText(text);
	apply_button->setEnabled(!differences.empty());
}


void MapCompareFeature::showDialog(const QString& title)
{
	if (!dialog)
	{
		dialog = new QDialog(controller.getWindow());
		
		list = new QTreeWidget();
		list->setHeaderLabels({tr("Change"), tr("Symbol"), tr("Map part")});
		list->setRootIsDecorated(false);
		list->setUniformRowHeights(true);
		connect(list, &QTreeWidget::currentItemChanged, this, &MapCompareFeature::showDifference);
		
		summary = new QLabel();
		summary->setWordWrap(true);
		
		auto* button_box = new QDialogButtonBox(QDialogButtonBox::Close);
		apply_button = button_box->addButton(tr("Take over"), QDialogButtonBox::ActionRole);
		connect(apply_button, &QAbstractButton::clicked, this, &MapCompareFeature::takeOver);
		connect(button_box, &QDialogButtonBox::rejected, &*dialog, &QDialog::hide);
		
		auto* layout = new QVBoxLayout();
		layout->addWidget(summary);
		layout->addWidget(list, 1);
		layout->addWidget(button_box);
		dialog->setLayout(layout);
		dialog->resize(600, 450);
	}
	
	dialog->setWindowTitle(title);
	const QSignalBlocker block(list);
	list->clear();
	differences.clear();
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
}


void MapCompareFeature::addItems(const std::vector<MapDifference>& new_differences, bool conflicts)
{
	const QSignalBlocker block(list);
	QList<QTreeWidgetItem*> items;
	items.reserve(int(new_differences.size()));
	for (auto const& difference : new_differences)
	{
		QString type;
		switch (difference.type)
		{
		case MapDifference::Added:
			type = tr("Added");
			break;
		case MapDifference::Removed:
			type = tr("Deleted");
			break;
		case MapDifference::Changed:
			type = tr("Changed");
			break;
		}
		if (conflicts)
			type = tr("Conflict: %1").arg(type);
		
		auto const* object = difference.after ? difference.after : difference.before;
		// The object may be deleted in both the original map and the current map.
		auto const symbol_name = object ? object->getSymbol()->getNumberAndPlainTextName() : QString{};
		auto* item = new QTreeWidgetItem({ type, symbol_name, difference.part_name });
		item->setCheckState(0, conflicts ? Qt::Unchecked : Qt::Checked);
		items.push_back(item);
	}
	list->addTopLevelItems(items);
	differences.insert(end(differences), begin(new_differences), end(new_differences));
	for (int i = 0; i < list->columnCount(); ++i)
		list->resizeColumnToContents(i);
}


bool MapCompareFeature::isValid(const MapDifference& difference) const
{
	if (!difference.before)
		return true;
	auto* map = controller.getMap();
	for (int i = 0; i < map->getNumParts(); ++i)
	{
		if (map->getPart(std::size_t(i))->contains(difference.before))
			return true;
	}
	return false;
}


void MapCompareFeature::showDifference()
{
	auto const index = list->indexOfTopLevelItem(list->currentItem());
	if (index < 0 || std::size_t(index) >= differences.size())
		return;
	auto const& difference = differences[std::size_t(index)];
	if (!isValid(difference))
	{
		summary->setText(tr("This object was changed. Please compare again."));
		return;
	}
	
	auto* map = controller.getMap();
	map->clearObjectSelection(false);
	if (difference.before && map->getCurrentPart()->contains(difference.before))
		map->addObjectToSelection(const_cast<Object*>(difference.before), false);
	map->emitSelectionChanged();
	controller.getMainWidget()->ensureVisibilityOfRect(difference.extent(), MapWidget::DiscreteZoom);
}


void MapCompareFeature::takeOver()
{
	std::vector<MapDifference> selected;
	for (int i = 0; i < list->topLevelItemCount(); ++i)
	{
		if (list->topLevelItem(i)->checkState(0) != Qt::Checked)
			continue;
		auto const& difference = differences[std::size_t(i)];
		if (!isValid(difference))
		{
			summary->setText(tr("The map was changed. Please compare again."));
			return;
		}
		selected.push_back(difference);
	}
	if (selected.empty())
		return;
	
	apply(controller, *other_map, selected);
	
	{
		// The pointers in the list are no longer valid.
		const QSignalBlocker block(list);
		list->clear();
		differences.clear();
	}
	apply_button->setEnabled(false);
	summary->setText(tr("%n change(s) taken over.", nullptr, int(selected.size())));
}


}  // namespace OpenOrienteering
