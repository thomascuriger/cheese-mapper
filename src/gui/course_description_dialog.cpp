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

#include "course_description_dialog.h"

#ifdef QT_PRINTSUPPORT_LIB

#include <algorithm>
#include <cstddef>

#include <Qt>
#include <QtGlobal>
#include <QAbstractButton>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLatin1String>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMarginsF>
#include <QMessageBox>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QRectF>
#include <QSizeF>
#include <QVBoxLayout>

#include "core/map.h"
#include "core/courses/course_layer.h"
#include "core/courses/course_setting.h"
#include "core/renderables/renderable.h"
#include "fileformats/course_data_export.h"
#include "gui/file_dialog.h"
#include "gui/util_gui.h"


namespace OpenOrienteering {

CourseDescriptionDialog::CourseDescriptionDialog(const Map& map, const QString& map_path, QWidget* parent)
: QDialog(parent)
, map(map)
, map_path(map_path)
, all_sheets(sheets(map))
{
	setWindowTitle(tr("Control descriptions"));
	
	list = new QListWidget();
	for (auto const& sheet : all_sheets)
	{
		auto* item = new QListWidgetItem(sheet.name, list);
		item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
		// All courses, or all controls if there is no course
		item->setCheckState(sheet.course >= 0 || all_sheets.size() == 1 ? Qt::Checked : Qt::Unchecked);
	}
	
	layout_box = new QComboBox();
	layout_box->addItems({ tr("One description on each page"), tr("Fill the pages with copies") });
	layout_box->setCurrentIndex(1);
	size_edit = Util::SpinBox::create(1, 3.0, 10.0, tr("mm"), 0.5);
	size_edit->setValue(CourseLayer::box_size);
	
	auto* form = new QFormLayout();
	form->addRow(tr("Layout:"), layout_box);
	form->addRow(tr("Size of the boxes:"), size_edit);
	
	auto* button_box = new QDialogButtonBox(QDialogButtonBox::Close);
	pdf_button = button_box->addButton(tr("Save as PDF..."), QDialogButtonBox::ActionRole);
	print_button = button_box->addButton(tr("Print..."), QDialogButtonBox::ActionRole);
	connect(button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(print_button, &QAbstractButton::clicked, this, &CourseDescriptionDialog::printClicked);
	connect(pdf_button, &QAbstractButton::clicked, this, &CourseDescriptionDialog::pdfClicked);
	connect(list, &QListWidget::itemChanged, this, &CourseDescriptionDialog::updateButtons);
	
	auto* layout = new QVBoxLayout(this);
	layout->addWidget(new QLabel(tr("Control descriptions:")));
	layout->addWidget(list, 1);
	layout->addLayout(form);
	layout->addWidget(button_box);
	resize(380, 380);
	updateButtons();
}

CourseDescriptionDialog::~CourseDescriptionDialog() = default;


// static
std::vector<CourseDescriptionDialog::Sheet> CourseDescriptionDialog::sheets(const Map& map)
{
	std::vector<Sheet> result;
	auto const& setting = map.courseSetting();
	for (std::size_t i = 0; i < setting.courses.size(); ++i)
	{
		auto const sequence = CourseSequence::parse(setting.courses[i].sequence);
		if (sequence.empty())
			continue;
		for (int variation = 0; variation < sequence.numVariations(); ++variation)
			result.push_back({int(i), variation, CourseDataExport::fullName(setting.courses[i], sequence, variation)});
	}
	if (!setting.controls.empty())
		result.push_back({-1, 0, tr("All controls")});
	return result;
}


// static
bool CourseDescriptionDialog::print(const Map& map, const std::vector<Sheet>& sheets, double box_size, bool fill_pages, QPrinter& printer)
{
	// The space between the copies, in mm
	constexpr auto gap = 5.0;
	
	CourseLayer layer;
	QPainter painter;
	for (auto const& sheet : sheets)
	{
		auto const rect = layer.showDescription(map.courseSetting(), sheet.course, sheet.variation, map.getScaleDenominator());
		if (rect.isEmpty())
			continue;
		if (!painter.isActive())
		{
			if (!painter.begin(&printer))
				return false;
		}
		else if (!printer.newPage())
		{
			return false;
		}
		
		// The outline needs some space, too.
		auto const page = printer.pageRect(QPrinter::Millimeter).size() - QSizeF(1, 1);
		auto const scale = std::min({ box_size / CourseLayer::box_size, page.width() / rect.width(), page.height() / rect.height() });
		auto const width = rect.width() * scale;
		auto const height = rect.height() * scale;
		auto const num_columns = fill_pages ? qMax(1, int((page.width() + gap) / (width + gap))) : 1;
		auto const num_rows = fill_pages ? qMax(1, int((page.height() + gap) / (height + gap))) : 1;
		auto const pixels_per_mm = printer.resolution() / 25.4;
		for (int row = 0; row < num_rows; ++row)
		{
			for (int column = 0; column < num_columns; ++column)
			{
				painter.save();
				painter.scale(pixels_per_mm, pixels_per_mm);
				painter.translate(0.5 + column * (width + gap), 0.5 + row * (height + gap));
				painter.scale(scale, scale);
				RenderConfig const config = { map, rect.adjusted(-1, -1, 1, 1), pixels_per_mm * scale, RenderConfig::NoOptions, 1.0 };
				layer.draw(&painter, config);
				painter.restore();
			}
		}
	}
	return painter.isActive() && painter.end();
}


// static
bool CourseDescriptionDialog::savePdf(const Map& map, const std::vector<Sheet>& sheets, double box_size, bool fill_pages, const QString& path)
{
	QPrinter printer(QPrinter::HighResolution);
	printer.setOutputFormat(QPrinter::PdfFormat);
	printer.setOutputFileName(path);
	printer.setDocName(QFileInfo(path).completeBaseName());
	printer.setPageLayout(QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Portrait, QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter));
	return print(map, sheets, box_size, fill_pages, printer);
}


std::vector<CourseDescriptionDialog::Sheet> CourseDescriptionDialog::selectedSheets() const
{
	std::vector<Sheet> result;
	for (int i = 0; i < list->count(); ++i)
	{
		if (list->item(i)->checkState() == Qt::Checked)
			result.push_back(all_sheets[std::size_t(i)]);
	}
	return result;
}


void CourseDescriptionDialog::updateButtons()
{
	auto const enabled = !selectedSheets().empty();
	print_button->setEnabled(enabled);
	pdf_button->setEnabled(enabled);
}


void CourseDescriptionDialog::printClicked()
{
	QPrinter printer(QPrinter::HighResolution);
	QPrintDialog dialog(&printer, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	if (print(map, selectedSheets(), size_edit->value(), layout_box->currentIndex() == 1, printer))
		accept();
	else
		QMessageBox::warning(this, tr("Error"), tr("Cannot print the control descriptions."));
}


void CourseDescriptionDialog::pdfClicked()
{
	auto const map_info = QFileInfo(map_path);
	auto const file_name = QString((map_path.isEmpty() ? QStringLiteral("map") : map_info.completeBaseName()) + QLatin1String("-descriptions.pdf"));
	auto const directory = map_path.isEmpty() ? QDir::home() : map_info.absoluteDir();
	auto path = FileDialog::getSaveFileName(this, tr("Save as PDF..."), directory.filePath(file_name), tr("PDF") + QLatin1String(" (*.pdf)"));
	if (path.isEmpty())
		return;
	if (!path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
		path += QLatin1String(".pdf");
	if (savePdf(map, selectedSheets(), size_edit->value(), layout_box->currentIndex() == 1, path))
		accept();
	else
		QMessageBox::warning(this, tr("Error"), tr("Cannot save file\n%1").arg(path));
}


}  // namespace OpenOrienteering

#endif // QT_PRINTSUPPORT_LIB
