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

#include "course_data_export.h"

#include <QtGlobal>
#include <QDateTime>
#include <QIODevice>
#include <QLatin1Char>
#include <QLatin1String>
#include <QXmlStreamWriter>

#include "mapper_config.h"  // IWYU pragma: keep

#include "core/georeferencing.h"
#include "core/latlon.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "util/xml_stream_util.h"


namespace OpenOrienteering {

namespace {

QLatin1String typeName(CourseControl::Type type)
{
	switch (type)
	{
	case CourseControl::Start:
		return QLatin1String("Start");
	case CourseControl::Control:
		return QLatin1String("Control");
	case CourseControl::Finish:
		return QLatin1String("Finish");
	}
	Q_UNREACHABLE();
}

}  // namespace


QString CourseDataExport::check() const
{
	auto const& setting = map.courseSetting();
	if (setting.courses.empty())
		return tr("There are no courses.");
	for (auto const& course : setting.courses)
	{
		QString error;
		auto const sequence = CourseSequence::parse(course.sequence, &error);
		if (!error.isEmpty())
			return tr("Course \"%1\": %2").arg(course.name, error);
		if (sequence.empty())
			return tr("Course \"%1\" is empty.").arg(course.name);
		auto const missing = setting.missingCodes(course);
		if (!missing.isEmpty())
			return tr("Course \"%1\": Unknown controls: %2").arg(course.name, missing.join(QLatin1String(", ")));
		if (course.num_teams > 0 && course.num_runners > 0)
		{
			relayRows(course, &error);
			if (!error.isEmpty())
				return tr("Course \"%1\": %2").arg(course.name, error);
		}
	}
	return {};
}


// static
QString CourseDataExport::fullName(const Course& course, const CourseSequence& sequence, int variation)
{
	auto const variation_name = sequence.variationName(variation);
	return variation_name.isEmpty() ? course.name : QString(course.name + QLatin1Char(' ') + variation_name);
}


bool CourseDataExport::writeIofXml(QIODevice& device) const
{
	if (!check().isEmpty())
		return false;
	
	auto const& setting = map.courseSetting();
	auto const& georef = map.getGeoreferencing();
	auto const scale = map.getScaleDenominator();
	
	QXmlStreamWriter xml(&device);
	xml.setAutoFormatting(true);
	xml.writeStartDocument();
	xml.writeDefaultNamespace(QLatin1String("http://www.orienteering.org/datastandard/3.0"));
	{
		XmlElementWriter course_data(xml, QLatin1String("CourseData"));
		course_data.writeAttribute(QLatin1String("iofVersion"), QLatin1String("3.0"));
		course_data.writeAttribute(QLatin1String("creator"), QLatin1String("OpenOrienteering Mapper " APP_VERSION));
		course_data.writeAttribute(QLatin1String("createTime"), QDateTime::currentDateTime().toString(Qt::ISODate));
		{
			XmlElementWriter event(xml, QLatin1String("Event"));
			xml.writeTextElement(QLatin1String("Name"), setting.event_name);
		}
		XmlElementWriter race_data(xml, QLatin1String("RaceCourseData"));
		for (auto const& control : setting.controls)
		{
			XmlElementWriter element(xml, QLatin1String("Control"));
			element.writeAttribute(QLatin1String("type"), typeName(control.type));
			xml.writeTextElement(QLatin1String("Id"), control.code);
			if (georef.getState() == Georeferencing::Geospatial)
			{
				auto const lat_lon = georef.toGeographicCoords(MapCoordF(control.position));
				XmlElementWriter position(xml, QLatin1String("Position"));
				position.writeAttribute(QLatin1String("lng"), lat_lon.longitude(), 7);
				position.writeAttribute(QLatin1String("lat"), lat_lon.latitude(), 7);
			}
		}
		for (auto const& course : setting.courses)
		{
			auto const sequence = CourseSequence::parse(course.sequence);
			for (int variation = 0; variation < sequence.numVariations(); ++variation)
			{
				auto const items = sequence.items(variation);
				XmlElementWriter element(xml, QLatin1String("Course"));
				xml.writeTextElement(QLatin1String("Name"), fullName(course, sequence, variation));
				if (sequence.numVariations() > 1)
					xml.writeTextElement(QLatin1String("CourseFamily"), course.name);
				if (!course.score)
					xml.writeTextElement(QLatin1String("Length"), QString::number(qRound(setting.length(items, scale))));
				if (course.climb > 0)
					xml.writeTextElement(QLatin1String("Climb"), QString::number(course.climb));
				for (std::size_t i = 0; i < items.size(); ++i)
				{
					XmlElementWriter control(xml, QLatin1String("CourseControl"));
					control.writeAttribute(QLatin1String("type"), typeName(setting.findControl(items[i].code)->type));
					if (course.score && setting.findControl(items[i].code)->type == CourseControl::Control)
						control.writeAttribute(QLatin1String("randomOrder"), QLatin1String("true"));
					xml.writeTextElement(QLatin1String("Control"), items[i].code);
					if (i > 0 && !course.score)
						xml.writeTextElement(QLatin1String("LegLength"), QString::number(qRound(setting.length({items[i - 1], items[i]}, scale))));
				}
			}
		}
		for (auto const& course : setting.courses)
		{
			auto const sequence = CourseSequence::parse(course.sequence);
			for (auto const& name : course.classes.split(QLatin1Char(',')))
			{
				if (name.trimmed().isEmpty())
					continue;
				XmlElementWriter assignment(xml, QLatin1String("ClassCourseAssignment"));
				xml.writeTextElement(QLatin1String("ClassName"), name.trimmed());
				// With forks, the class is assigned to all variations.
				if (sequence.numVariations() > 1)
					xml.writeTextElement(QLatin1String("CourseFamily"), course.name);
				else
					xml.writeTextElement(QLatin1String("CourseName"), course.name);
			}
		}
		for (auto const& course : setting.courses)
		{
			auto const rows = relayRows(course, nullptr);
			for (std::size_t i = 0; i < rows.size(); i += std::size_t(course.num_runners))
			{
				XmlElementWriter team(xml, QLatin1String("TeamCourseAssignment"));
				xml.writeTextElement(QLatin1String("BibNumber"), QString::number(rows[i].team));
				for (std::size_t k = i; k < i + std::size_t(course.num_runners); ++k)
				{
					XmlElementWriter member(xml, QLatin1String("TeamMemberCourseAssignment"));
					xml.writeTextElement(QLatin1String("Leg"), QString::number(rows[k].runner));
					xml.writeTextElement(QLatin1String("CourseName"), rows[k].course);
					xml.writeTextElement(QLatin1String("CourseFamily"), course.name);
				}
			}
		}
	}
	xml.writeEndDocument();
	return !xml.hasError();
}


std::vector<CourseDataExport::Statistics> CourseDataExport::statistics() const
{
	auto const& setting = map.courseSetting();
	std::vector<Statistics> result;
	for (auto const& course : setting.courses)
	{
		auto const sequence = CourseSequence::parse(course.sequence);
		if (sequence.empty())
			continue;
		for (int variation = 0; variation < sequence.numVariations(); ++variation)
		{
			auto const items = sequence.items(variation);
			auto count = 0;
			for (auto const& item : items)
			{
				auto const* control = setting.findControl(item.code);
				if (control && control->type == CourseControl::Control)
					++count;
			}
			result.push_back({fullName(course, sequence, variation), count, setting.length(items, map.getScaleDenominator()), course.climb});
		}
	}
	return result;
}


std::vector<CourseDataExport::Usage> CourseDataExport::controlUsage() const
{
	auto const& setting = map.courseSetting();
	std::vector<Usage> result;
	for (auto const& control : setting.controls)
		result.push_back({control.code, {}});
	for (auto const& course : setting.courses)
	{
		auto const codes = CourseSequence::parse(course.sequence).codes();
		for (auto& usage : result)
		{
			if (codes.contains(usage.code))
				usage.courses.push_back(course.name);
		}
	}
	return result;
}


// static
std::vector<CourseDataExport::RelayRow> CourseDataExport::relayRows(const Course& course, QString* error)
{
	std::vector<RelayRow> result;
	auto const sequence = CourseSequence::parse(course.sequence, error);
	if (sequence.empty())
		return result;
	auto const teams = sequence.assignRelay(course.num_teams, course.num_runners, error);
	for (std::size_t team = 0; team < teams.size(); ++team)
	{
		for (std::size_t runner = 0; runner < teams[team].size(); ++runner)
		{
			auto const variation = teams[team][runner];
			QStringList codes;
			for (auto const& item : sequence.items(variation))
				codes.push_back(item.code);
			result.push_back({int(team) + 1, int(runner) + 1, fullName(course, sequence, variation), codes});
		}
	}
	return result;
}


}  // namespace OpenOrienteering
