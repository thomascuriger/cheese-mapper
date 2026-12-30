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

#include "course_setting.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numeric>
#include <utility>

#include <QtGlobal>
#include <QChar>
#include <QCoreApplication>
#include <QLatin1Char>
#include <QLatin1String>
#include <QStringRef>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include "util/xml_stream_util.h"


namespace OpenOrienteering {

namespace {

struct Translation
{
	Q_DECLARE_TR_FUNCTIONS(OpenOrienteering::CourseSetting)
};

bool isSeparator(QChar c)
{
	return c.isSpace() || c == QLatin1Char(',');
}

bool isOperator(QChar c)
{
	return QString::fromLatin1("()[]|/").contains(c);
}

struct Token
{
	QString text;
	int start;
	bool is_code;
};

std::vector<Token> tokenize(const QString& text)
{
	std::vector<Token> tokens;
	for (int i = 0; i < text.length(); )
	{
		if (isSeparator(text[i]))
		{
			++i;
			continue;
		}
		auto const start = i++;
		auto const is_code = !isOperator(text[start]);
		if (is_code)
		{
			while (i < text.length() && !isSeparator(text[i]) && !isOperator(text[i]))
				++i;
		}
		tokens.push_back({text.mid(start, i - start), start, is_code});
	}
	return tokens;
}

int factorial(int n)
{
	return n <= 1 ? 1 : n * factorial(n - 1);
}

/// Returns the permutation of 0 to n-1 with the given index, in lexicographical order.
std::vector<int> permutation(int n, int index)
{
	std::vector<int> pool(std::size_t(n), 0);
	std::iota(begin(pool), end(pool), 0);
	std::vector<int> result;
	for (int i = n; i > 0; --i)
	{
		auto const f = factorial(i - 1);
		auto const it = begin(pool) + (index / f) % i;
		result.push_back(*it);
		pool.erase(it);
	}
	return result;
}

QString choiceName(int choice)
{
	return choice < 26 ? QString(QLatin1Char(char('A' + choice))) : QString::number(choice + 1);
}

}  // namespace



// ### CourseSequence ###

int CourseSequence::Element::numChoices() const
{
	switch (type)
	{
	case Single:
		return 1;
	case Fork:
		return int(branches.size());
	case Loops:
		return factorial(int(branches.size()));
	}
	Q_UNREACHABLE();
}


// static
CourseSequence CourseSequence::parse(const QString& text, QString* error)
{
	auto const fail = [error](const QString& message) {
		if (error)
			*error = message;
		return CourseSequence{};
	};
	if (error)
		error->clear();
	
	CourseSequence result;
	auto closing = QString{};      // the operator which ends the current fork or loops
	auto position = 0;
	CourseItem* last = nullptr;    // the control which could be marked as map exchange
	for (auto const& token : tokenize(text))
	{
		if (token.is_code)
		{
			auto item = CourseItem{};
			item.code = token.text;
			item.position = position++;
			if (closing.isEmpty())
				result.elements_.push_back({Element::Single, {{item}}});
			else
				result.elements_.back().branches.back().push_back(item);
			last = &result.elements_.back().branches.back().back();
		}
		else if (token.text == QLatin1String("/"))
		{
			if (!last)
				return fail(Translation::tr("A map exchange (/) must follow a control."));
			last->exchange = true;
		}
		else if (token.text == QLatin1String("(") || token.text == QLatin1String("["))
		{
			if (!closing.isEmpty())
				return fail(Translation::tr("Forks and loops can't be nested."));
			auto const is_fork = token.text == QLatin1String("(");
			closing = is_fork ? QStringLiteral(")") : QStringLiteral("]");
			result.elements_.push_back({is_fork ? Element::Fork : Element::Loops, {{}}});
			last = nullptr;
		}
		else if (token.text == QLatin1String("|"))
		{
			if (closing.isEmpty())
				return fail(Translation::tr("Branches (|) must be enclosed by parentheses or brackets."));
			result.elements_.back().branches.push_back({});
			last = nullptr;
		}
		else
		{
			if (token.text != closing)
				return fail(Translation::tr("Unexpected \"%1\".").arg(token.text));
			if (result.elements_.back().branches.size() < 2)
				return fail(Translation::tr("Forks and loops need at least two branches, separated by \"|\"."));
			if (result.elements_.back().type == Element::Loops && result.elements_.back().branches.size() > std::size_t(max_loops))
				return fail(Translation::tr("There are too many loops."));
			closing.clear();
			last = nullptr;
		}
	}
	if (!closing.isEmpty())
		return fail(Translation::tr("Missing \"%1\".").arg(closing));
	
	auto num_variations = 1.0;
	for (auto const& element : result.elements_)
		num_variations *= element.numChoices();
	if (num_variations > max_variations)
		return fail(Translation::tr("There are too many variations."));
	return result;
}


int CourseSequence::numVariations() const
{
	auto result = 1;
	for (auto const& element : elements_)
		result *= element.numChoices();
	return result;
}


std::vector<int> CourseSequence::choices(int variation) const
{
	std::vector<int> result(elements_.size(), 0);
	for (auto i = elements_.size(); i > 0; --i)
	{
		auto const n = elements_[i - 1].numChoices();
		result[i - 1] = variation % n;
		variation /= n;
	}
	return result;
}


int CourseSequence::variationFor(const std::vector<int>& choices) const
{
	auto result = 0;
	for (std::size_t i = 0; i < elements_.size(); ++i)
		result = result * elements_[i].numChoices() + choices[i];
	return result;
}


std::vector<CourseItem> CourseSequence::items(int variation) const
{
	std::vector<CourseItem> result;
	auto const choice = choices(variation);
	auto const append = [&result](const std::vector<CourseItem>& branch) {
		result.insert(end(result), begin(branch), end(branch));
	};
	for (std::size_t i = 0; i < elements_.size(); ++i)
	{
		auto const& element = elements_[i];
		if (element.type == Element::Loops)
		{
			for (auto index : permutation(int(element.branches.size()), choice[i]))
				append(element.branches[std::size_t(index)]);
		}
		else
		{
			append(element.branches[std::size_t(choice[i])]);
		}
	}
	return result;
}


QString CourseSequence::variationName(int variation) const
{
	QStringList names;
	auto const choice = choices(variation);
	for (std::size_t i = 0; i < elements_.size(); ++i)
	{
		auto const& element = elements_[i];
		if (element.type == Element::Fork)
		{
			names.push_back(choiceName(choice[i]));
		}
		else if (element.type == Element::Loops)
		{
			QString name;
			for (auto index : permutation(int(element.branches.size()), choice[i]))
				name += choiceName(index);
			names.push_back(name);
		}
	}
	return names.join(QLatin1Char('-'));
}


QStringList CourseSequence::codes() const
{
	QStringList result;
	for (auto const& element : elements_)
	{
		for (auto const& branch : element.branches)
		{
			for (auto const& item : branch)
				result.push_back(item.code);
		}
	}
	result.removeDuplicates();
	return result;
}


std::vector<std::vector<int>> CourseSequence::assignRelay(int num_teams, int num_runners, QString* error) const
{
	std::vector<std::vector<int>> result;
	if (num_teams < 1 || num_runners < 1)
		return result;
	
	// For each fork, the different ways to assign the branches to the runners
	constexpr std::size_t max_arrangements = 1000;
	std::vector<std::vector<std::vector<int>>> arrangements(elements_.size());
	for (std::size_t i = 0; i < elements_.size(); ++i)
	{
		if (elements_[i].type != Element::Fork)
			continue;
		auto const n = elements_[i].numChoices();
		if (num_runners % n != 0)
		{
			if (error)
				*error = Translation::tr("The number of runners must be a multiple of the number of branches (%1).").arg(n);
			return result;
		}
		std::vector<int> arrangement;
		for (int runner = 0; runner < num_runners; ++runner)
			arrangement.push_back(runner / (num_runners / n));
		do
			arrangements[i].push_back(arrangement);
		while (arrangements[i].size() < max_arrangements && std::next_permutation(begin(arrangement), end(arrangement)));
	}
	
	for (int team = 0; team < num_teams; ++team)
	{
		result.emplace_back();
		for (int runner = 0; runner < num_runners; ++runner)
		{
			std::vector<int> choice(elements_.size(), 0);
			auto index = std::size_t(team);
			for (std::size_t i = 0; i < elements_.size(); ++i)
			{
				if (elements_[i].type == Element::Fork)
				{
					auto const n = arrangements[i].size();
					choice[i] = arrangements[i][index % n][std::size_t(runner)];
					index /= n;
				}
				else if (elements_[i].type == Element::Loops)
				{
					choice[i] = (team + runner) % elements_[i].numChoices();
				}
			}
			result.back().push_back(variationFor(choice));
		}
	}
	return result;
}



// ### CourseSetting ###

const CourseControl* CourseSetting::findControl(const QString& code) const
{
	auto const it = std::find_if(begin(controls), end(controls), [&code](const CourseControl& control) { return control.code == code; });
	return it == end(controls) ? nullptr : &*it;
}

CourseControl* CourseSetting::findControl(const QString& code)
{
	return const_cast<CourseControl*>(static_cast<const CourseSetting*>(this)->findControl(code));
}


QString CourseSetting::nextCode(CourseControl::Type type) const
{
	auto const prefix = type == CourseControl::Start ? QStringLiteral("S") : (type == CourseControl::Finish ? QStringLiteral("F") : QString{});
	// 66, 68, 86, 89, 98, 99 and the like could be misread.
	auto const ambiguous = [](int number) {
		auto const text = QString::number(number);
		auto rotated = QString{};
		for (auto c : text)
		{
			switch (c.toLatin1())
			{
			case '6':
				rotated.prepend(QLatin1Char('9'));
				break;
			case '8':
			case '0':
			case '1':
				rotated.prepend(c);
				break;
			case '9':
				rotated.prepend(QLatin1Char('6'));
				break;
			default:
				return false;
			}
		}
		return rotated != text;
	};
	for (int i = type == CourseControl::Control ? first_code : 1; ; ++i)
	{
		auto const code = QString(prefix + QString::number(i));
		if (!findControl(code) && (type != CourseControl::Control || !ambiguous(i)))
			return code;
	}
}


// static
bool CourseSetting::isValidCode(const QString& code)
{
	return !code.isEmpty() && std::none_of(code.begin(), code.end(), [](QChar c) { return isSeparator(c) || isOperator(c); });
}


bool CourseSetting::renameControl(const QString& old_code, const QString& new_code)
{
	auto* control = findControl(old_code);
	if (old_code == new_code)
		return control;
	if (!control || !isValidCode(new_code) || findControl(new_code))
		return false;
	
	control->code = new_code;
	for (auto& leg : legs)
	{
		if (leg.from == old_code)
			leg.from = new_code;
		if (leg.to == old_code)
			leg.to = new_code;
	}
	for (auto& course : courses)
	{
		auto const tokens = tokenize(course.sequence);
		for (auto it = tokens.rbegin(); it != tokens.rend(); ++it)
		{
			if (it->is_code && it->text == old_code)
				course.sequence.replace(it->start, it->text.length(), new_code);
		}
	}
	return true;
}


void CourseSetting::removeControl(const QString& code)
{
	controls.erase(std::remove_if(begin(controls), end(controls), [&code](const CourseControl& control) { return control.code == code; }), end(controls));
	legs.erase(std::remove_if(begin(legs), end(legs), [&code](const CourseLeg& leg) { return leg.from == code || leg.to == code; }), end(legs));
	for (auto& course : courses)
	{
		auto const tokens = tokenize(course.sequence);
		for (auto i = tokens.size(); i > 0; --i)
		{
			auto const& token = tokens[i - 1];
			if (!token.is_code || token.text != code)
				continue;
			// The mark for map exchange belongs to the control.
			auto end = token.start + token.text.length();
			if (i < tokens.size() && tokens[i].text == QLatin1String("/"))
				end = tokens[i].start + 1;
			course.sequence.remove(token.start, end - token.start);
		}
		course.sequence = course.sequence.simplified();
	}
}


void CourseSetting::appendToCourse(std::size_t index, const QString& code)
{
	auto const* control = findControl(code);
	if (index >= courses.size() || !control)
		return;
	
	auto& sequence = courses[index].sequence;
	sequence = sequence.trimmed();
	auto const tokens = tokenize(sequence);
	auto const type_of = [this](const Token& token) {
		auto const* other = token.is_code ? findControl(token.text) : nullptr;
		return other ? other->type : CourseControl::Control;
	};
	auto const has_start  = !tokens.empty() && type_of(tokens.front()) == CourseControl::Start;
	auto const has_finish = !tokens.empty() && type_of(tokens.back()) == CourseControl::Finish;
	switch (control->type)
	{
	case CourseControl::Start:
		if (has_start)
			sequence.replace(tokens.front().start, tokens.front().text.length(), code);
		else
			sequence.prepend(code + QLatin1Char(' '));
		break;
	case CourseControl::Finish:
		if (has_finish)
			sequence.replace(tokens.back().start, tokens.back().text.length(), code);
		else
			sequence.append(QLatin1Char(' ') + code);
		break;
	case CourseControl::Control:
		if (has_finish)
			sequence.insert(tokens.back().start, code + QLatin1Char(' '));
		else
			sequence.append(QLatin1Char(' ') + code);
		break;
	}
	sequence = sequence.trimmed();
}


namespace {

/// Returns the index of the token for the given position, or -1.
int tokenIndex(const std::vector<Token>& tokens, int position)
{
	auto count = 0;
	for (std::size_t i = 0; i < tokens.size(); ++i)
	{
		if (tokens[i].is_code && count++ == position)
			return int(i);
	}
	return -1;
}

bool hasExchange(const std::vector<Token>& tokens, int index)
{
	return std::size_t(index) + 1 < tokens.size() && tokens[std::size_t(index) + 1].text == QLatin1String("/");
}

}  // namespace


void CourseSetting::insertIntoCourse(std::size_t index, int position, const QString& code)
{
	if (index >= courses.size())
		return;
	auto& sequence = courses[index].sequence;
	auto const tokens = tokenize(sequence);
	auto const token_index = tokenIndex(tokens, position);
	if (token_index < 0)
	{
		sequence.prepend(code + QLatin1Char(' '));
	}
	else
	{
		auto const& last_token = tokens[std::size_t(hasExchange(tokens, token_index) ? token_index + 1 : token_index)];
		sequence.insert(last_token.start + last_token.text.length(), QString(QLatin1Char(' ') + code + QLatin1Char(' ')));
	}
	sequence = sequence.simplified();
}


void CourseSetting::removeFromCourse(std::size_t index, int position)
{
	if (index >= courses.size())
		return;
	auto& sequence = courses[index].sequence;
	auto const tokens = tokenize(sequence);
	auto const token_index = tokenIndex(tokens, position);
	if (token_index < 0)
		return;
	auto const& first_token = tokens[std::size_t(token_index)];
	auto const& last_token = tokens[std::size_t(hasExchange(tokens, token_index) ? token_index + 1 : token_index)];
	sequence.replace(first_token.start, last_token.start + last_token.text.length() - first_token.start, QStringLiteral(" "));
	sequence = sequence.simplified();
}


void CourseSetting::setExchange(std::size_t index, int position, bool exchange)
{
	if (index >= courses.size())
		return;
	auto& sequence = courses[index].sequence;
	auto const tokens = tokenize(sequence);
	auto const token_index = tokenIndex(tokens, position);
	if (token_index < 0 || hasExchange(tokens, token_index) == exchange)
		return;
	auto const& token = tokens[std::size_t(token_index)];
	if (exchange)
		sequence.insert(token.start + token.text.length(), QStringLiteral(" / "));
	else
		sequence.remove(tokens[std::size_t(token_index) + 1].start, 1);
	sequence = sequence.simplified();
}


int CourseSetting::bestInsertion(const std::vector<CourseItem>& items, const MapCoordF& position, int first, int last) const
{
	last = std::min(last, int(items.size()) - 1);
	first = std::max(first, 0);
	if (last <= first)
		return last;
	auto const* last_control = findControl(items.back().code);
	if (last + 1 == int(items.size()) && (!last_control || last_control->type != CourseControl::Finish))
		return last;
	
	auto best = last - 1;
	auto best_detour = std::numeric_limits<double>::max();
	for (int i = first + 1; i <= last; ++i)
	{
		auto const* from = findControl(items[std::size_t(i) - 1].code);
		auto const* to = findControl(items[std::size_t(i)].code);
		if (!from || !to)
			continue;
		auto const from_position = MapCoordF(from->position);
		auto const to_position = MapCoordF(to->position);
		auto const detour = from_position.distanceTo(position) + position.distanceTo(to_position) - from_position.distanceTo(to_position);
		if (detour < best_detour)
		{
			best = i - 1;
			best_detour = detour;
		}
	}
	return best;
}


QStringList CourseSetting::unusedControls() const
{
	QStringList used;
	for (auto const& course : courses)
		used += CourseSequence::parse(course.sequence).codes();
	QStringList result;
	for (auto const& control : controls)
	{
		if (control.type == CourseControl::Control && !used.contains(control.code))
			result.push_back(control.code);
	}
	return result;
}


QString CourseSetting::uniqueCourseName(const QString& name) const
{
	auto const exists = [this](const QString& name) {
		return std::any_of(begin(courses), end(courses), [&name](const Course& course) { return course.name == name; });
	};
	auto result = name;
	for (int i = 2; exists(result); ++i)
		result = name + QLatin1Char(' ') + QString::number(i);
	return result;
}


std::size_t CourseSetting::addCourse(Course course)
{
	course.name = uniqueCourseName(course.name.trimmed().isEmpty() ? Translation::tr("Course %1").arg(courses.size() + 1) : course.name.trimmed());
	courses.push_back(course);
	auto const index = courses.size() - 1;
	if (course.sequence.isEmpty())
	{
		// Most courses have got the same start and finish.
		for (auto type : { CourseControl::Start, CourseControl::Finish })
		{
			auto const it = std::find_if(begin(controls), end(controls), [type](const CourseControl& control) { return control.type == type; });
			if (it != end(controls))
				appendToCourse(index, it->code);
		}
	}
	return index;
}


void CourseSetting::duplicateCourse(std::size_t index)
{
	if (index >= courses.size())
		return;
	auto course = courses[index];
	auto const original_name = course.name;
	course.name = uniqueCourseName(course.name);
	courses.insert(begin(courses) + std::ptrdiff_t(index) + 1, course);
	for (std::size_t i = 0, count = specials.size(); i < count; ++i)
	{
		if (specials[i].course != original_name)
			continue;
		auto special = specials[i];
		special.course = course.name;
		specials.push_back(special);
	}
}


void CourseSetting::removeCourse(std::size_t index)
{
	if (index >= courses.size())
		return;
	auto const name = courses[index].name;
	courses.erase(begin(courses) + std::ptrdiff_t(index));
	specials.erase(std::remove_if(begin(specials), end(specials), [&name](const CourseSpecial& special) { return special.course == name; }), end(specials));
}


bool CourseSetting::renameCourse(std::size_t index, const QString& name)
{
	if (index >= courses.size() || name.isEmpty())
		return false;
	if (courses[index].name == name)
		return true;
	if (uniqueCourseName(name) != name)
		return false;
	for (auto& special : specials)
	{
		if (special.course == courses[index].name)
			special.course = name;
	}
	courses[index].name = name;
	return true;
}


std::vector<MapCoordF> CourseSetting::legPoints(const QString& from, const QString& to) const
{
	std::vector<MapCoordF> points;
	auto const* first = findControl(from);
	auto const* last = findControl(to);
	if (!first || !last)
		return points;
	points.emplace_back(first->position);
	for (auto const& leg : legs)
	{
		if (leg.from == from && leg.to == to)
		{
			for (auto const& bend : leg.bends)
				points.emplace_back(bend);
		}
	}
	points.emplace_back(last->position);
	return points;
}


void CourseSetting::setBends(const QString& from, const QString& to, const std::vector<MapCoord>& bends)
{
	legs.erase(std::remove_if(begin(legs), end(legs), [&](const CourseLeg& leg) { return leg.from == from && leg.to == to; }), end(legs));
	if (!bends.empty())
		legs.push_back({from, to, bends});
}


bool CourseSetting::isVisible(const CourseSpecial& special, int course) const
{
	return special.course.isEmpty() || (course >= 0 && std::size_t(course) < courses.size() && courses[std::size_t(course)].name == special.course);
}


QStringList CourseSetting::missingCodes(const Course& course) const
{
	auto codes = CourseSequence::parse(course.sequence).codes();
	codes.erase(std::remove_if(codes.begin(), codes.end(), [this](const QString& code) { return findControl(code); }), codes.end());
	return codes;
}


double CourseSetting::length(const std::vector<CourseItem>& items, unsigned int scale_denominator) const
{
	auto result = 0.0;
	const CourseControl* previous = nullptr;
	for (auto const& item : items)
	{
		auto const* control = findControl(item.code);
		if (!control)
			continue;
		if (previous)
		{
			auto const points = legPoints(previous->code, control->code);
			for (std::size_t i = 1; i < points.size(); ++i)
				result += points[i - 1].distanceTo(points[i]);
		}
		previous = control;
	}
	return 0.001 * result * scale_denominator;
}


// static
std::vector<std::size_t> CourseSetting::mapParts(const std::vector<CourseItem>& items)
{
	std::vector<std::size_t> result = { 0 };
	for (std::size_t i = 1; i + 1 < items.size(); ++i)
	{
		if (items[i].exchange)
			result.push_back(i);
	}
	result.push_back(items.empty() ? 0 : items.size() - 1);
	return result;
}


template <class Function>
void CourseSetting::applyToCoords(const Function& function)
{
	for (auto& leg : legs)
		std::for_each(begin(leg.bends), end(leg.bends), function);
	for (auto& special : specials)
		std::for_each(begin(special.coords), end(special.coords), function);
}

void CourseSetting::scale(double factor, const MapCoordF& center)
{
	auto const apply = [&](MapCoord& coord) { coord = MapCoord(center + (MapCoordF(coord) - center) * factor); };
	applyToCoords(apply);
	for (auto& control : controls)
		apply(control.position);
	for (auto& course : courses)
		apply(course.description_position);
}


void CourseSetting::rotate(double rotation, const MapCoordF& center)
{
	auto const apply = [&](MapCoord& coord) {
		auto offset = MapCoordF(coord) - center;
		offset.rotate(-rotation);
		coord = MapCoord(center + offset);
	};
	applyToCoords(apply);
	for (auto& control : controls)
		apply(control.position);
	for (auto& course : courses)
		apply(course.description_position);
}


void CourseSetting::save(QXmlStreamWriter& xml) const
{
	XmlElementWriter element(xml, QLatin1String("courses"));
	element.writeAttribute(QLatin1String("event"), event_name);
	element.writeAttribute(QLatin1String("symbol_scale"), symbol_scale, 3);
	element.writeAttribute(QLatin1String("first_code"), first_code);
	for (auto const& control : controls)
	{
		XmlElementWriter control_element(xml, QLatin1String("control"));
		control_element.writeAttribute(QLatin1String("type"), int(control.type));
		control_element.writeAttribute(QLatin1String("code"), control.code);
		control_element.writeAttribute(QLatin1String("x"), control.position.nativeX());
		control_element.writeAttribute(QLatin1String("y"), control.position.nativeY());
		if (control.has_label_offset)
		{
			control_element.writeAttribute(QLatin1String("label_x"), control.label_offset.nativeX());
			control_element.writeAttribute(QLatin1String("label_y"), control.label_offset.nativeY());
		}
		for (int i = 0; i < CourseControl::num_columns; ++i)
		{
			auto const& text = control.description[std::size_t(i)];
			if (!text.isEmpty())
				xml.writeAttribute(QString(QLatin1Char(char('c' + i))), text);
		}
	}
	for (auto const& course : courses)
	{
		XmlElementWriter course_element(xml, QLatin1String("course"));
		course_element.writeAttribute(QLatin1String("name"), course.name);
		course_element.writeAttribute(QLatin1String("sequence"), course.sequence);
		course_element.writeAttribute(QLatin1String("climb"), course.climb);
		if (!course.classes.isEmpty())
			course_element.writeAttribute(QLatin1String("classes"), course.classes);
		if (course.score)
			course_element.writeAttribute(QLatin1String("score"), 1);
		if (course.label != Course::LabelNumber)
			course_element.writeAttribute(QLatin1String("label"), int(course.label));
		if (course.first_number != 1)
			course_element.writeAttribute(QLatin1String("first_number"), course.first_number);
		if (course.num_teams > 0 && course.num_runners > 0)
		{
			course_element.writeAttribute(QLatin1String("teams"), course.num_teams);
			course_element.writeAttribute(QLatin1String("runners"), course.num_runners);
		}
		if (course.has_description_position)
		{
			course_element.writeAttribute(QLatin1String("description_x"), course.description_position.nativeX());
			course_element.writeAttribute(QLatin1String("description_y"), course.description_position.nativeY());
		}
	}
	auto const write_coords = [&xml](const std::vector<MapCoord>& coords) {
		for (auto const& coord : coords)
		{
			XmlElementWriter coord_element(xml, QLatin1String("point"));
			coord_element.writeAttribute(QLatin1String("x"), coord.nativeX());
			coord_element.writeAttribute(QLatin1String("y"), coord.nativeY());
		}
	};
	for (auto const& leg : legs)
	{
		XmlElementWriter leg_element(xml, QLatin1String("leg"));
		leg_element.writeAttribute(QLatin1String("from"), leg.from);
		leg_element.writeAttribute(QLatin1String("to"), leg.to);
		write_coords(leg.bends);
	}
	for (auto const& special : specials)
	{
		XmlElementWriter special_element(xml, QLatin1String("special"));
		special_element.writeAttribute(QLatin1String("symbol"), special.symbol);
		if (!special.course.isEmpty())
			special_element.writeAttribute(QLatin1String("course"), special.course);
		write_coords(special.coords);
	}
}


// static
CourseSetting CourseSetting::load(QXmlStreamReader& xml)
{
	CourseSetting result;
	XmlElementReader element(xml);
	result.event_name = element.attribute<QString>(QLatin1String("event"));
	auto const symbol_scale = element.attribute<double>(QLatin1String("symbol_scale"));
	if (symbol_scale > 0)
		result.symbol_scale = symbol_scale;
	auto const first_code = element.attribute<int>(QLatin1String("first_code"));
	if (first_code > 0)
		result.first_code = first_code;
	
	auto const read_coords = [&xml]() {
		std::vector<MapCoord> coords;
		while (xml.readNextStartElement())
		{
			XmlElementReader coord_element(xml);
			if (xml.name() != QLatin1String("point"))
				continue;
			MapCoord coord;
			coord.setNativeX(coord_element.attribute<int>(QLatin1String("x")));
			coord.setNativeY(coord_element.attribute<int>(QLatin1String("y")));
			coords.push_back(coord);
		}
		return coords;
	};
	
	while (xml.readNextStartElement())
	{
		if (xml.name() == QLatin1String("control"))
		{
			XmlElementReader control_element(xml);
			CourseControl control;
			control.type = CourseControl::Type(qBound(0, control_element.attribute<int>(QLatin1String("type")), 2));
			control.code = control_element.attribute<QString>(QLatin1String("code"));
			control.position.setNativeX(control_element.attribute<int>(QLatin1String("x")));
			control.position.setNativeY(control_element.attribute<int>(QLatin1String("y")));
			control.has_label_offset = control_element.hasAttribute(QLatin1String("label_x"));
			control.label_offset.setNativeX(control_element.attribute<int>(QLatin1String("label_x")));
			control.label_offset.setNativeY(control_element.attribute<int>(QLatin1String("label_y")));
			for (int i = 0; i < CourseControl::num_columns; ++i)
			{
				const char name[] = { char('c' + i), 0 };
				control.description[std::size_t(i)] = control_element.attribute<QString>(QLatin1String(name));
			}
			if (isValidCode(control.code) && !result.findControl(control.code))
				result.controls.push_back(control);
		}
		else if (xml.name() == QLatin1String("course"))
		{
			XmlElementReader course_element(xml);
			Course course;
			course.name = course_element.attribute<QString>(QLatin1String("name"));
			course.sequence = course_element.attribute<QString>(QLatin1String("sequence"));
			course.climb = course_element.attribute<int>(QLatin1String("climb"));
			course.classes = course_element.attribute<QString>(QLatin1String("classes"));
			course.score = course_element.attribute<int>(QLatin1String("score")) != 0;
			course.label = Course::Label(qBound(0, course_element.attribute<int>(QLatin1String("label")), 2));
			if (course_element.hasAttribute(QLatin1String("first_number")))
				course.first_number = course_element.attribute<int>(QLatin1String("first_number"));
			course.num_teams = course_element.attribute<int>(QLatin1String("teams"));
			course.num_runners = course_element.attribute<int>(QLatin1String("runners"));
			course.has_description_position = course_element.hasAttribute(QLatin1String("description_x"));
			course.description_position.setNativeX(course_element.attribute<int>(QLatin1String("description_x")));
			course.description_position.setNativeY(course_element.attribute<int>(QLatin1String("description_y")));
			result.courses.push_back(course);
		}
		else if (xml.name() == QLatin1String("leg"))
		{
			CourseLeg leg;
			leg.from = xml.attributes().value(QLatin1String("from")).toString();
			leg.to = xml.attributes().value(QLatin1String("to")).toString();
			leg.bends = read_coords();
			if (!leg.bends.empty())
				result.legs.push_back(leg);
		}
		else if (xml.name() == QLatin1String("special"))
		{
			CourseSpecial special;
			special.symbol = xml.attributes().value(QLatin1String("symbol")).toString();
			special.course = xml.attributes().value(QLatin1String("course")).toString();
			special.coords = read_coords();
			if (!special.coords.empty())
				result.specials.push_back(special);
		}
		else
		{
			xml.skipCurrentElement();
		}
	}
	return result;
}


}  // namespace OpenOrienteering
