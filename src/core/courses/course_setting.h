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

#ifndef OPENORIENTEERING_COURSE_SETTING_H
#define OPENORIENTEERING_COURSE_SETTING_H

#include <array>
#include <cstddef>
#include <vector>

#include <QString>
#include <QStringList>

#include "core/map_coord.h"

class QXmlStreamReader;
class QXmlStreamWriter;

namespace OpenOrienteering {


/** A start, control or finish. */
struct CourseControl
{
	enum Type
	{
		Start   = 0,
		Control = 1,
		Finish  = 2
	};
	
	/// The number of variable columns (C to H) of the control description
	static constexpr int num_columns = 6;
	
	Type type = Control;
	QString code;       ///< Unique, e.g. "S1", "31", "F1"
	MapCoord position;
	
	/// The columns C to H: numbers of symbols in the symbol set "Course Design",
	/// or text (for dimensions).
	std::array<QString, num_columns> description;
	
	/// The center of the number, relative to the control. The default is chosen automatically.
	MapCoord label_offset;
	bool has_label_offset = false;
};


/** An element of the course of a single runner. */
struct CourseItem
{
	QString code;
	bool exchange = false;  ///< There is a map exchange or map flip at this control.
	int position = -1;      ///< The number of the control in the sequence's text
};


/**
 * The parsed form of the sequence of controls.
 * 
 * Controls are separated by spaces. More elements:
 * - "31 / 32": Map exchange (or map flip) at control 31
 * - "(32 33 | 34)": Fork, each runner takes one of the branches
 * - "[32 33 31 | 34 35 31]": Loops, each runner takes all of the branches, in
 *   different order
 * 
 * Forks and loops can't be nested.
 */
class CourseSequence
{
public:
	struct Element
	{
		enum Type { Single, Fork, Loops };
		Type type = Single;
		std::vector<std::vector<CourseItem>> branches;
		
		int numChoices() const;
	};
	
	static constexpr int max_loops = 5;
	static constexpr int max_variations = 10000;
	
	/** Parses the text. If there is an error, sets the error text and returns an empty sequence. */
	static CourseSequence parse(const QString& text, QString* error = nullptr);
	
	const std::vector<Element>& elements() const { return elements_; }
	
	bool empty() const { return elements_.empty(); }
	
	/** The number of different courses. */
	int numVariations() const;
	
	/** Returns the controls for the given variation. */
	std::vector<CourseItem> items(int variation) const;
	
	/** Returns a name such as "A-B", or an empty string if there is only one variation. */
	QString variationName(int variation) const;
	
	/** Returns all control codes, without duplicates. */
	QStringList codes() const;
	
	/**
	 * Assigns the variations to the runners of relay teams.
	 * 
	 * All teams run the same legs in total. Returns a list of variations for
	 * each team, or an empty list (and an error) if the number of runners isn't
	 * a multiple of the number of branches of each fork.
	 */
	std::vector<std::vector<int>> assignRelay(int num_teams, int num_runners, QString* error = nullptr) const;
	
private:
	std::vector<int> choices(int variation) const;
	int variationFor(const std::vector<int>& choices) const;
	
	std::vector<Element> elements_;
};


struct Course
{
	enum Label
	{
		LabelNumber        = 0,
		LabelCode          = 1,
		LabelNumberAndCode = 2
	};
	
	QString name;
	QString classes;         ///< Class names, separated by commas. The second line of the control description
	bool score = false;      ///< The controls can be visited in any order.
	Label label = LabelNumber;
	int first_number = 1;
	QString sequence;        ///< \see CourseSequence
	int climb       = 0;     ///< in meters
	int num_teams   = 0;     ///< for relays
	int num_runners = 0;     ///< for relays, runners per team
	bool has_description_position = false;
	MapCoord description_position;  ///< Top left corner of the control description sheet
};


/// The bends of the line between two controls. This is valid for all courses.
struct CourseLeg
{
	QString from;
	QString to;
	std::vector<MapCoord> bends;
};


/// Other elements of the overprint, e.g. crossing points or out-of-bounds areas
struct CourseSpecial
{
	QString symbol;                ///< The number in the symbol set "Course Design"
	std::vector<MapCoord> coords;
	QString course;                ///< The name of the course, or empty for all courses
};


/**
 * The controls and courses of a map.
 */
class CourseSetting
{
public:
	QString event_name;
	double symbol_scale = 1.0;  ///< Scale factor for the course symbols (not for the descriptions)
	int first_code = 31;        ///< For new controls
	std::vector<CourseControl> controls;
	std::vector<Course> courses;
	std::vector<CourseLeg> legs;        ///< Only legs with bends
	std::vector<CourseSpecial> specials;
	
	bool empty() const { return controls.empty() && courses.empty() && specials.empty() && event_name.isEmpty(); }
	
	const CourseControl* findControl(const QString& code) const;
	CourseControl* findControl(const QString& code);
	
	/** Returns an unused code. */
	QString nextCode(CourseControl::Type type) const;
	
	/** Returns true if the code can be used in course sequences. */
	static bool isValidCode(const QString& code);
	
	/** Changes the code, also in the courses. Returns false if the new code is invalid or in use. */
	bool renameControl(const QString& old_code, const QString& new_code);
	
	/** Deletes the control, also from the courses. */
	void removeControl(const QString& code);
	
	/**
	 * Adds the control to the end of the course.
	 * 
	 * Start and finish stay at the beginning and end, replacing the previous ones.
	 */
	void appendToCourse(std::size_t course, const QString& code);
	
	/**
	 * Inserts the control after the given position in the course's sequence.
	 * 
	 * A position of -1 is the beginning of the course. \see CourseItem::position
	 */
	void insertIntoCourse(std::size_t course, int position, const QString& code);
	
	/** Removes the control at the given position of the sequence from the course. The control is kept. */
	void removeFromCourse(std::size_t course, int position);
	
	/** Adds or removes the map exchange at the given position of the sequence. */
	void setExchange(std::size_t course, int position, bool exchange);
	
	/**
	 * Returns the index of the item after which a new control causes the smallest detour.
	 * 
	 * If the course has got no finish yet, this is the last item.
	 * Only legs between the items first and last are considered.
	 */
	int bestInsertion(const std::vector<CourseItem>& items, const MapCoordF& position, int first, int last) const;
	
	/** Returns the codes of controls (without start and finish) which are not part of any course. */
	QStringList unusedControls() const;
	
	/** Returns a name which isn't used by other courses. */
	QString uniqueCourseName(const QString& name) const;
	
	/** Adds a course with the most common start and finish. Returns its index. */
	std::size_t addCourse(Course course);
	
	/** Creates a copy with another name after the given course. */
	void duplicateCourse(std::size_t course);
	
	void removeCourse(std::size_t course);
	
	/** Changes the name. Returns false if the name is empty or in use. */
	bool renameCourse(std::size_t course, const QString& name);
	
	/** Returns the points of the line between the centers of two controls, or an empty vector. */
	std::vector<MapCoordF> legPoints(const QString& from, const QString& to) const;
	
	/** Changes the bends of the line between two controls. */
	void setBends(const QString& from, const QString& to, const std::vector<MapCoord>& bends);
	
	/** Returns true if the element is displayed for the course, or for all controls (-1). */
	bool isVisible(const CourseSpecial& special, int course) const;
	
	/** Returns the codes in the sequence which don't exist. */
	QStringList missingCodes(const Course& course) const;
	
	/** Returns the length of the straight legs, in meters. Missing controls are ignored. */
	double length(const std::vector<CourseItem>& items, unsigned int scale_denominator) const;
	
	/** Returns the number of the part's first item for each map part, plus the end. */
	static std::vector<std::size_t> mapParts(const std::vector<CourseItem>& items);
	
private:
	/** Calls the function for the coordinates of bends and other elements. */
	template <class Function>
	void applyToCoords(const Function& function);
	
public:
	void scale(double factor, const MapCoordF& center);
	void rotate(double rotation, const MapCoordF& center);
	
	/** Writes the element "courses". */
	void save(QXmlStreamWriter& xml) const;
	
	/** Reads the current element, which must be written by save(). */
	static CourseSetting load(QXmlStreamReader& xml);
};


/** Selects what is displayed. This is not saved. */
struct CourseView
{
	/// Results of the route analysis
	struct RouteLine
	{
		MapCoordVector coords;
		int rank;  ///< 0 for the fastest route of a leg
	};
	std::vector<RouteLine> routes;
	bool visible  = true;
	int course    = -1;  ///< The index of the course, or -1 for all controls
	int variation = 0;
	int part      = -1;  ///< The part of the course between map exchanges, or -1 for all
	bool show_description = true;
	
	/// What is selected by the user
	enum Selection
	{
		NoSelection,
		ItemSelected,     ///< A control of the course, with the index in the variation's items
		LegSelected,      ///< A leg, with the index of its first item
		ControlSelected,  ///< A control when all controls are displayed, with its index
		SpecialSelected   ///< Another element, with its index
	};
	Selection selection = NoSelection;
	int selected = -1;
	
	void select(Selection type, int index)
	{
		selection = type;
		selected = index;
	}
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_COURSE_SETTING_H
