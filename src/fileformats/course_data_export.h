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

#ifndef OPENORIENTEERING_COURSE_DATA_EXPORT_H
#define OPENORIENTEERING_COURSE_DATA_EXPORT_H

#include <vector>

#include <QCoreApplication>
#include <QString>
#include <QStringList>

#include "core/courses/course_setting.h"

class QIODevice;

namespace OpenOrienteering {

class Map;


/**
 * Exports the courses of a map for other programs.
 */
class CourseDataExport
{
	Q_DECLARE_TR_FUNCTIONS(OpenOrienteering::CourseDataExport)
public:
	explicit CourseDataExport(const Map& map) : map(map) {}
	
	/** Returns errors which prevent the export, or an empty string. */
	QString check() const;
	
	/** Writes course data in the format of the IOF Interface Standard 3.0. */
	bool writeIofXml(QIODevice& device) const;
	
	
	struct Statistics
	{
		QString name;       ///< Including the variation
		int num_controls;
		double length;      ///< in meters
		int climb;          ///< in meters
	};
	
	/** Returns the data of all courses, including variations. */
	std::vector<Statistics> statistics() const;
	
	struct Usage
	{
		QString code;
		QStringList courses;
	};
	
	/** Returns the courses for each control. */
	std::vector<Usage> controlUsage() const;
	
	struct RelayRow
	{
		int team;
		int runner;
		QString course;     ///< Including the variation
		QStringList codes;
	};
	
	/** Returns the assignment of variations to runners. */
	static std::vector<RelayRow> relayRows(const Course& course, QString* error);
	
	/** Returns the name of the course, including the variation. */
	static QString fullName(const Course& course, const CourseSequence& sequence, int variation);
	
private:
	const Map& map;
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_DATA_EXPORT_H
