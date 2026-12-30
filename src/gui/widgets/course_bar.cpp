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

#include "course_bar.h"

#include <Qt>
#include <QAction>
#include <QHBoxLayout>
#include <QMenu>
#include <QPoint>
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "core/map.h"
#include "core/courses/course_setting.h"


namespace OpenOrienteering {

CourseBar::CourseBar(Map& map, const std::vector<QAction*>& tool_actions, QAction* add_course_action, const std::vector<QAction*>& course_actions, QWidget* parent)
: QWidget(parent)
, map(map)
, course_actions(course_actions)
{
	auto* tool_bar = new QToolBar();
	tool_bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	tool_bar->setIconSize({20, 20});
	for (auto* action : tool_actions)
	{
		if (!action)
		{
			tool_bar->addSeparator();
			continue;
		}
		tool_bar->addAction(action);
		if (action->menu())
			static_cast<QToolButton*>(tool_bar->widgetForAction(action))->setPopupMode(QToolButton::InstantPopup);
	}
	
	tabs = new QTabBar();
	tabs->setExpanding(false);
	tabs->setDrawBase(false);
	tabs->setUsesScrollButtons(true);
	// Taking the focus finishes editing in the control description window.
	tabs->setFocusPolicy(Qt::ClickFocus);
	tabs->setContextMenuPolicy(Qt::CustomContextMenu);
	auto* add_button = new QToolButton();
	add_button->setDefaultAction(add_course_action);
	add_button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	add_button->setAutoRaise(true);
	auto* tab_layout = new QHBoxLayout();
	tab_layout->addWidget(tabs);
	tab_layout->addWidget(add_button);
	tab_layout->addStretch(1);
	
	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	layout->addWidget(tool_bar);
	layout->addLayout(tab_layout);
	
	connect(tabs, &QTabBar::currentChanged, this, &CourseBar::selectCourse);
	connect(tabs, &QTabBar::tabBarDoubleClicked, this, [this](int index) {
		if (index > 0)
			emit courseActivated();
	});
	connect(tabs, &QWidget::customContextMenuRequested, this, &CourseBar::showContextMenu);
	connect(&map, &Map::courseSettingChanged, this, &CourseBar::update);
	update();
}

CourseBar::~CourseBar() = default;


void CourseBar::update()
{
	auto const& setting = map.courseSetting();
	auto const& view = map.courseView();
	setVisible(!setting.empty());
	
	updating = true;
	auto const count = int(setting.courses.size()) + 1;
	while (tabs->count() > count)
		tabs->removeTab(tabs->count() - 1);
	while (tabs->count() < count)
		tabs->addTab(QString{});
	for (int i = 0; i < count; ++i)
	{
		auto text = i == 0 ? tr("All controls") : setting.courses[std::size_t(i) - 1].name;
		tabs->setTabToolTip(i, i == 0 ? tr("All controls of the event") : tr("Double click for properties, right click for more actions"));
		text.replace(QLatin1Char('&'), QLatin1String("&&"));
		if (tabs->tabText(i) != text)
			tabs->setTabText(i, text);
	}
	tabs->setCurrentIndex(view.course >= 0 && view.course + 1 < count ? view.course + 1 : 0);
	updating = false;
}


void CourseBar::selectCourse(int index)
{
	if (updating || index < 0)
		return;
	tabs->clearFocus();
	auto view = map.courseView();
	if (view.course == index - 1 && view.visible)
		return;
	view.visible = true;
	view.course = index - 1;
	view.variation = 0;
	view.part = -1;
	view.select(CourseView::NoSelection, -1);
	map.setCourseView(view);
}


void CourseBar::showContextMenu(const QPoint& position)
{
	auto const index = tabs->tabAt(position);
	if (index <= 0)
		return;
	tabs->setCurrentIndex(index);
	QMenu menu;
	for (auto* action : course_actions)
		menu.addAction(action);
	menu.exec(tabs->mapToGlobal(position));
}


}  // namespace OpenOrienteering
