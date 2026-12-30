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

#ifndef OPENORIENTEERING_COURSE_DESCRIPTION_DIALOG_H
#define OPENORIENTEERING_COURSE_DESCRIPTION_DIALOG_H

#ifdef QT_PRINTSUPPORT_LIB

#include <vector>

#include <QDialog>
#include <QObject>
#include <QString>

class QComboBox;
class QDoubleSpinBox;
class QListWidget;
class QPrinter;
class QPushButton;
class QWidget;

namespace OpenOrienteering {

class Map;


/**
 * Prints control descriptions, or saves them as PDF file.
 */
class CourseDescriptionDialog : public QDialog
{
Q_OBJECT
public:
	/// A control description
	struct Sheet
	{
		int course;     ///< The index of the course, or -1 for all controls
		int variation;
		QString name;
	};
	
	/** The parameter map_path is used for suggesting a file name. */
	CourseDescriptionDialog(const Map& map, const QString& map_path, QWidget* parent = nullptr);
	~CourseDescriptionDialog() override;
	
	/** Returns the descriptions of all courses and variations, and of all controls. */
	static std::vector<Sheet> sheets(const Map& map);
	
	/**
	 * Prints the descriptions. Each one starts on a new page.
	 * 
	 * \param box_size   The size of the boxes in mm. Long descriptions are reduced to the size of the page.
	 * \param fill_pages Fill each page with copies of the description.
	 */
	static bool print(const Map& map, const std::vector<Sheet>& sheets, double box_size, bool fill_pages, QPrinter& printer);
	
	/** Creates a PDF file with pages of size A4. */
	static bool savePdf(const Map& map, const std::vector<Sheet>& sheets, double box_size, bool fill_pages, const QString& path);
	
private:
	std::vector<Sheet> selectedSheets() const;
	void updateButtons();
	void printClicked();
	void pdfClicked();
	
	const Map& map;
	QString map_path;
	std::vector<Sheet> all_sheets;
	QListWidget* list;
	QComboBox* layout_box;
	QDoubleSpinBox* size_edit;
	QPushButton* print_button;
	QPushButton* pdf_button;
	
	Q_DISABLE_COPY(CourseDescriptionDialog)
};


}  // namespace OpenOrienteering

#endif // QT_PRINTSUPPORT_LIB

#endif // OPENORIENTEERING_COURSE_DESCRIPTION_DIALOG_H
