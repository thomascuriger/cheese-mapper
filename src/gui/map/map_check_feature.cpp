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

#include "map_check_feature.h"

#include <algorithm>
#include <cstddef>
#include <memory>

#include <Qt>
#include <QtGlobal>
#include <QAbstractButton>
#include <QAction>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include "core/map.h"
#include "core/map_part.h"
#include "core/objects/object.h"
#include "core/symbols/symbol.h"
#include "gui/main_window.h"
#include "gui/util_gui.h"
#include "gui/map/map_editor.h"
#include "undo/undo.h"


namespace OpenOrienteering {

namespace {

struct TypeDefault
{
	ObjectProblem::Type type;
	bool enabled;
};

// Line ends and gaps depend on the mapper's intention, so they are optional.
constexpr TypeDefault type_defaults[] = {
    { ObjectProblem::AreaTooSmall,     true  },
    { ObjectProblem::LineTooShort,     true  },
    { ObjectProblem::GapTooSmall,      false },
    { ObjectProblem::Duplicate,        true  },
    { ObjectProblem::SelfIntersection, true  },
    { ObjectProblem::InvalidGeometry,  true  },
    { ObjectProblem::Undershoot,       false },
    { ObjectProblem::Overshoot,        false },
};

}  // namespace


MapCheckFeature::MapCheckFeature(MapEditorController& controller)
: QObject{nullptr}
, controller{controller}
{
	show_action = new QAction(tr("&Check map..."), this);
	show_action->setMenuRole(QAction::NoRole);
	show_action->setStatusTip(tr("Find objects which are too small, duplicate or otherwise faulty."));
	connect(show_action, &QAction::triggered, this, &MapCheckFeature::showDialog);
}


MapCheckFeature::~MapCheckFeature()
{
	if (dialog)
	{
		dialog->hide();
		dialog->deleteLater();
	}
}


void MapCheckFeature::setEnabled(bool enabled)
{
	show_action->setEnabled(enabled);
	if (dialog)
		dialog->setEnabled(enabled);
}


// static
QString MapCheckFeature::problemName(ObjectProblem::Type type)
{
	switch (type)
	{
	case ObjectProblem::InvalidGeometry:
		return tr("Invalid object");
	case ObjectProblem::AreaTooSmall:
		return tr("Area too small");
	case ObjectProblem::LineTooShort:
		return tr("Line too short");
	case ObjectProblem::Duplicate:
		return tr("Duplicate object");
	case ObjectProblem::SelfIntersection:
		return tr("Area boundary crosses itself");
	case ObjectProblem::Undershoot:
		return tr("Line ends before another line");
	case ObjectProblem::Overshoot:
		return tr("Line ends behind another line");
	case ObjectProblem::GapTooSmall:
		return tr("Gap too small");
	}
	Q_UNREACHABLE();
}


// static
int MapCheckFeature::fixProblems(MapEditorController& controller, const ObjectCheckOptions& options)
{
	auto* map = controller.getMap();
	auto* part = map->getCurrentPart();
	auto const problems = findObjectProblems(*part, options);
	auto undo_step = fixObjectProblems(*map, *part, problems);
	if (!undo_step)
		return 0;
	
	map->push(undo_step.release());
	map->emitSelectionChanged();
	map->emitSelectionEdited();
	auto const remaining = findObjectProblems(*part, options);
	return qMax(0, int(problems.size()) - int(remaining.size()));
}


void MapCheckFeature::showDialog()
{
	auto* window = controller.getWindow();
	if (!window)
		return;
	
	if (!dialog)
	{
		dialog = new QDialog(window);
		dialog->setWindowTitle(tr("Check map"));
		
		auto* types_layout = new QGridLayout();
		type_items.clear();
		for (auto const& item : type_defaults)
		{
			auto* check_box = new QCheckBox(problemName(item.type));
			check_box->setChecked(item.enabled);
			auto const index = int(type_items.size());
			types_layout->addWidget(check_box, index / 2, index % 2);
			type_items.push_back({item.type, check_box});
		}
		
		auto const defaults = ObjectCheckOptions{};
		gap_edit = Util::SpinBox::create(2, 0.01, 5.0, tr("mm", "millimeters"), 0.05);
		gap_edit->setValue(defaults.minimum_gap);
		tolerance_edit = Util::SpinBox::create(2, 0.03, 5.0, tr("mm", "millimeters"), 0.05);
		tolerance_edit->setValue(defaults.end_tolerance);
		
		auto* form_layout = new QFormLayout();
		form_layout->addRow(tr("Minimum gap:"), gap_edit);
		form_layout->addRow(tr("Maximum distance of line ends:"), tolerance_edit);
		
		problem_list = new QTreeWidget();
		problem_list->setHeaderLabels({tr("Problem"), tr("Symbol"), tr("Actual size"), tr("Required size")});
		problem_list->setRootIsDecorated(false);
		problem_list->setUniformRowHeights(true);
		connect(problem_list, &QTreeWidget::currentItemChanged, this, &MapCheckFeature::showProblem);
		connect(problem_list, &QTreeWidget::itemClicked, this, &MapCheckFeature::showProblem);
		
		summary = new QLabel();
		summary->setWordWrap(true);
		
		auto* button_box = new QDialogButtonBox(QDialogButtonBox::Close);
		auto* check_button = button_box->addButton(tr("Check"), QDialogButtonBox::ActionRole);
		check_button->setDefault(true);
		fix_button = button_box->addButton(tr("Fix all"), QDialogButtonBox::ActionRole);
		fix_button->setToolTip(tr("Delete duplicate and invalid objects, and connect line ends."));
		connect(check_button, &QAbstractButton::clicked, this, &MapCheckFeature::check);
		connect(fix_button, &QAbstractButton::clicked, this, &MapCheckFeature::fix);
		connect(button_box, &QDialogButtonBox::rejected, &*dialog, &QDialog::hide);
		
		auto* layout = new QVBoxLayout();
		layout->addLayout(types_layout);
		layout->addLayout(form_layout);
		layout->addWidget(problem_list, 1);
		layout->addWidget(summary);
		layout->addWidget(button_box);
		dialog->setLayout(layout);
		dialog->resize(600, 500);
	}
	
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
	check();
}


ObjectCheckOptions MapCheckFeature::options() const
{
	ObjectCheckOptions options;
	options.types = {};
	for (auto const& item : type_items)
		options.types.setFlag(item.type, item.check_box->isChecked());
	options.end_tolerance = tolerance_edit->value();
	options.minimum_gap = gap_edit->value();
	return options;
}


void MapCheckFeature::check()
{
	problems = findObjectProblems(*controller.getMap()->getCurrentPart(), options());
	
	const QSignalBlocker block(problem_list);
	problem_list->clear();
	auto const locale = QLocale();
	auto const to_text = [&locale](const ObjectProblem& problem, double value) {
		if (value <= 0)
			return QString{};
		auto const unit = problem.type == ObjectProblem::AreaTooSmall ? tr("mm²") : tr("mm", "millimeters");
		return QString(locale.toString(value, 'f', 2) + QLatin1Char(' ') + unit);
	};
	QList<QTreeWidgetItem*> items;
	items.reserve(int(problems.size()));
	for (auto const& problem : problems)
	{
		items.push_back(new QTreeWidgetItem({
		    problemName(problem.type),
		    problem.object->getSymbol()->getNumberAndPlainTextName(),
		    to_text(problem, problem.value),
		    to_text(problem, problem.required)
		}));
	}
	problem_list->addTopLevelItems(items);
	for (int i = 0; i < problem_list->columnCount(); ++i)
		problem_list->resizeColumnToContents(i);
	
	fix_button->setEnabled(std::any_of(begin(problems), end(problems), [](const ObjectProblem& problem) {
		return ObjectProblem::isFixable(problem.type);
	}));
	summary->setText(problems.empty()
	                 ? tr("No problems found.")
	                 : tr("%n problem(s) found.", nullptr, int(problems.size())));
}


void MapCheckFeature::fix()
{
	auto const count = fixProblems(controller, options());
	check();
	summary->setText(tr("%n problem(s) fixed.", nullptr, count) + QLatin1Char(' ') + summary->text());
}


void MapCheckFeature::showProblem()
{
	auto const index = problem_list->indexOfTopLevelItem(problem_list->currentItem());
	if (index < 0 || std::size_t(index) >= problems.size())
		return;
	
	// The object may have been deleted or replaced since the check.
	auto* map = controller.getMap();
	auto* object = problems[std::size_t(index)].object;
	if (!map->getCurrentPart()->contains(object))
	{
		summary->setText(tr("This object was changed. Please check again."));
		return;
	}
	
	map->clearObjectSelection(false);
	map->addObjectToSelection(object, true);
	map->ensureVisibilityOfSelectedObjects(Map::FullVisibility);
	controller.setEditTool();
}


}  // namespace OpenOrienteering
