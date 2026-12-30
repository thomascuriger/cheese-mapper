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

#include "map_diff.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <Qt>
#include <QtGlobal>
#include <QHash>
#include <QPointF>

#include "core/georeferencing.h"
#include "core/map.h"
#include "core/map_coord.h"
#include "core/map_part.h"
#include "core/objects/object.h"
#include "core/symbols/symbol.h"
#include "undo/map_part_undo.h"
#include "undo/object_undo.h"
#include "undo/undo.h"
#include "util/util.h"


namespace OpenOrienteering {

namespace {

/// The maximum distance of a moved object, in mm on the map
constexpr double max_distance = 5.0;


struct Item
{
	const Object* object;
	const MapPart* part;
	QString symbol_key;
	bool matched = false;
};

struct Match
{
	const Item* before;  // or nullptr
	const Item* after;   // or nullptr
	bool equal;
};


QString symbolKey(const Symbol* symbol)
{
	return symbol ? QString(symbol->getNumberAsString() + QLatin1Char(' ') + symbol->getPlainTextName()) : QString{};
}


std::vector<Item> collectItems(const Map& map)
{
	QHash<const Symbol*, QString> keys;
	std::vector<Item> items;
	items.reserve(std::size_t(map.getNumObjects()));
	for (int p = 0; p < map.getNumParts(); ++p)
	{
		const MapPart* part = map.getPart(std::size_t(p));
		for (int i = 0; i < part->getNumObjects(); ++i)
		{
			auto const* object = part->getObject(i);
			auto const* symbol = object->getSymbol();
			auto key = keys.constFind(symbol);
			if (key == keys.constEnd())
				key = keys.insert(symbol, symbolKey(symbol));
			items.push_back({object, part, *key});
		}
	}
	return items;
}


quint64 positionKey(const MapCoord& coord)
{
	return (quint64(quint32(coord.nativeX())) << 32) | quint32(coord.nativeY());
}

const MapCoord& firstCoord(const Object* object)
{
	return object->getRawCoordinateVector().front();
}


bool haveSameShape(const Object* first, const Object* second)
{
	auto const& a = first->getRawCoordinateVector();
	auto const& b = second->getRawCoordinateVector();
	return first->getType() == second->getType()
	       && a.size() == b.size()
	       && std::equal(begin(a), end(a), begin(b));
}


/**
 * Determines the corresponding objects.
 * 
 * The result refers to the given items.
 */
std::vector<Match> matchItems(std::vector<Item>& before, std::vector<Item>& after)
{
	std::vector<Match> matches;
	matches.reserve(std::max(before.size(), after.size()));
	auto const add_match = [&matches](Item& a, Item& b, bool equal) {
		a.matched = true;
		b.matched = true;
		matches.push_back({&a, &b, equal});
	};
	
	// Equal objects, and then objects with the same shape
	std::unordered_multimap<quint64, Item*> by_position;
	for (auto& item : after)
	{
		if (!item.object->getRawCoordinateVector().empty())
			by_position.emplace(positionKey(firstCoord(item.object)), &item);
	}
	for (auto const must_be_equal : { true, false })
	{
		for (auto& item : before)
		{
			if (item.matched || item.object->getRawCoordinateVector().empty())
				continue;
			auto const range = by_position.equal_range(positionKey(firstCoord(item.object)));
			auto const match = std::find_if(range.first, range.second, [&](auto const& candidate) {
				auto const* other = candidate.second;
				if (other->matched)
					return false;
				return must_be_equal
				       ? (item.symbol_key == other->symbol_key && item.object->equals(other->object, false))
				       : haveSameShape(item.object, other->object);
			});
			if (match != range.second)
				add_match(item, *match->second, must_be_equal);
		}
	}
	
	// Paths with common points
	std::unordered_multimap<quint64, Item*> by_point;
	for (auto& item : after)
	{
		if (item.matched || item.object->getType() != Object::Path)
			continue;
		for (auto const& coord : item.object->getRawCoordinateVector())
			by_point.emplace(positionKey(coord), &item);
	}
	for (auto& item : before)
	{
		if (item.matched || item.object->getType() != Object::Path)
			continue;
		std::unordered_map<Item*, std::size_t> counts;
		for (auto const& coord : item.object->getRawCoordinateVector())
		{
			auto const range = by_point.equal_range(positionKey(coord));
			std::unordered_set<Item*> found;
			for (auto it = range.first; it != range.second; ++it)
			{
				if (!it->second->matched && found.insert(it->second).second)
					++counts[it->second];
			}
		}
		// Going through the items in map order for a well-defined result
		Item* best = nullptr;
		std::size_t best_count = 0;
		for (auto const& count : counts)
		{
			auto const min_size = std::min(item.object->getRawCoordinateVector().size(), count.first->object->getRawCoordinateVector().size());
			// Neighbouring objects may share some points, too.
			auto const same_symbol = item.symbol_key == count.first->symbol_key;
			if (count.second * (same_symbol ? 3 : 2) < min_size || (!same_symbol && count.second < 3))
				continue;
			if (count.second > best_count || (count.second == best_count && count.first < best))
			{
				best = count.first;
				best_count = count.second;
			}
		}
		if (best)
			add_match(item, *best, false);
	}
	
	// Moved objects
	QHash<QString, std::vector<Item*>> by_symbol;
	for (auto& item : after)
	{
		if (!item.matched && !item.object->getRawCoordinateVector().empty())
			by_symbol[item.symbol_key].push_back(&item);
	}
	for (auto& item : before)
	{
		if (item.matched || item.object->getRawCoordinateVector().empty())
			continue;
		auto const candidates = by_symbol.constFind(item.symbol_key);
		if (candidates == by_symbol.constEnd())
			continue;
		Item* best = nullptr;
		auto best_distance = max_distance;
		for (auto* candidate : *candidates)
		{
			if (candidate->matched
			    || candidate->object->getType() != item.object->getType()
			    || candidate->object->getRawCoordinateVector().size() != item.object->getRawCoordinateVector().size())
				continue;
			auto const distance = MapCoordF(firstCoord(item.object)).distanceTo(MapCoordF(firstCoord(candidate->object)));
			if (distance < best_distance)
			{
				best = candidate;
				best_distance = distance;
			}
		}
		if (best)
			add_match(item, *best, false);
	}
	
	for (auto const& item : before)
	{
		if (!item.matched)
			matches.push_back({&item, nullptr, false});
	}
	for (auto const& item : after)
	{
		if (!item.matched)
			matches.push_back({nullptr, &item, false});
	}
	return matches;
}


MapDifference toDifference(const Match& match)
{
	auto const type = !match.before ? MapDifference::Added : (!match.after ? MapDifference::Removed : MapDifference::Changed);
	return {
		type,
		match.before ? match.before->object : nullptr,
		match.after ? match.after->object : nullptr,
		(match.before ? match.before : match.after)->part->getName()
	};
}


bool areEqual(const Item& first, const Item& second)
{
	return first.symbol_key == second.symbol_key && first.object->equals(second.object, false);
}


/**
 * Maps the symbols of the other map to the symbols of the target map.
 */
QHash<const Symbol*, const Symbol*> mapSymbols(Map& target, const Map& other, const std::vector<MapDifference>& differences)
{
	QHash<QString, const Symbol*> target_symbols;
	for (int i = target.getNumSymbols() - 1; i >= 0; --i)
		target_symbols.insert(symbolKey(target.getSymbol(i)), target.getSymbol(i));
	
	QHash<const Symbol*, const Symbol*> result;
	std::vector<bool> missing(std::size_t(other.getNumSymbols()), false);
	auto any_missing = false;
	for (auto const& difference : differences)
	{
		if (!difference.after)
			continue;
		auto const* symbol = difference.after->getSymbol();
		if (result.contains(symbol))
			continue;
		auto const* target_symbol = target_symbols.value(symbolKey(symbol));
		if (target_symbol && target_symbol->getType() == symbol->getType())
		{
			result.insert(symbol, target_symbol);
			continue;
		}
		auto const index = other.findSymbolIndex(symbol);
		if (index >= 0)
		{
			missing[std::size_t(index)] = true;
			any_missing = true;
		}
		else
		{
			result.insert(symbol, symbol);  // undefined symbols are not owned by the map
		}
	}
	if (any_missing)
	{
		auto const imported = target.importMap(other, Map::MinimalSymbolImport, &missing);
		for (auto it = imported.constBegin(); it != imported.constEnd(); ++it)
		{
			if (!result.contains(it.key()))
				result.insert(it.key(), it.value());
		}
	}
	return result;
}

}  // namespace



QRectF MapDifference::extent() const
{
	QRectF result;
	for (auto const* object : { before, after })
	{
		if (object)
		{
			object->update();
			rectIncludeSafe(result, object->getExtent());
			// Objects may be invisible, or have just a single point.
			for (auto const& coord : object->getRawCoordinateVector())
			{
				auto const pos = QPointF(MapCoordF(coord));
				rectIncludeSafe(result, QRectF(pos, pos).adjusted(-0.5, -0.5, 0.5, 0.5));
			}
		}
	}
	return result;
}


bool haveSameCoordinates(const Map& first, const Map& second)
{
	auto const& a = first.getGeoreferencing();
	auto const& b = second.getGeoreferencing();
	if (a.getScaleDenominator() != b.getScaleDenominator())
		return false;
	if (a.getState() != b.getState())
		return false;
	if (a.getState() == Georeferencing::Geospatial && a.getProjectedCRSSpec() != b.getProjectedCRSSpec())
		return false;
	
	// 0.01 mm on the map
	auto const tolerance = 0.00001 * a.getScaleDenominator();
	for (auto const& coord : { MapCoordF(0, 0), MapCoordF(100, 0), MapCoordF(0, 100) })
	{
		auto const offset = a.toProjectedCoords(coord) - b.toProjectedCoords(coord);
		if (qAbs(offset.x()) > tolerance || qAbs(offset.y()) > tolerance)
			return false;
	}
	return true;
}


std::vector<MapDifference> compareMaps(const Map& before, const Map& after)
{
	auto before_items = collectItems(before);
	auto after_items = collectItems(after);
	std::vector<MapDifference> differences;
	for (auto const& match : matchItems(before_items, after_items))
	{
		if (!match.equal)
			differences.push_back(toDifference(match));
	}
	return differences;
}


MergeResult mergeChanges(const Map& target, const Map& base, const Map& other)
{
	// Each match needs its own set of items.
	auto base_items = collectItems(base);
	auto target_items = collectItems(target);
	std::unordered_map<const Object*, Match> in_target;
	std::vector<const Item*> added_in_target;
	for (auto const& match : matchItems(base_items, target_items))
	{
		if (match.before)
			in_target.insert({match.before->object, match});
		else
			added_in_target.push_back(match.after);
	}
	
	auto base_items_2 = collectItems(base);
	auto other_items = collectItems(other);
	MergeResult result;
	for (auto const& match : matchItems(base_items_2, other_items))
	{
		if (match.equal)
			continue;
		
		auto difference = toDifference(match);
		if (difference.type == MapDifference::Added)
		{
			auto const already_there = std::find_if(begin(added_in_target), end(added_in_target), [&match](const Item* item) {
				return areEqual(*item, *match.after);
			});
			if (already_there == end(added_in_target))
				result.changes.push_back(difference);
			else
				added_in_target.erase(already_there);
			continue;
		}
		
		auto const& target_match = in_target.at(match.before->object);
		if (!target_match.after && !match.after)
			continue;  // deleted in both maps
		if (target_match.after && match.after && areEqual(*target_match.after, *match.after))
			continue;  // same change in both maps
		
		difference.before = target_match.after ? target_match.after->object : nullptr;
		if (target_match.equal)
			result.changes.push_back(difference);
		else
			result.conflicts.push_back(difference);
	}
	return result;
}


std::unique_ptr<UndoStep> applyDifferences(Map& target, const Map& other, const std::vector<MapDifference>& differences)
{
	if (differences.empty())
		return {};
	
	auto const symbols = mapSymbols(target, other, differences);
	auto const copy_object = [&symbols](const Object* object) {
		auto* copy = object->duplicate();
		copy->setSymbol(symbols.value(object->getSymbol(), object->getSymbol()), true);
		return copy;
	};
	
	auto undo_step = std::make_unique<CombinedUndoStep>(&target);
	
	// Adding missing parts at the end doesn't change the index of the others.
	auto const find_part = [&target](const QString& name) {
		for (int i = 0; i < target.getNumParts(); ++i)
		{
			if (target.getPart(std::size_t(i))->getName().compare(name, Qt::CaseInsensitive) == 0)
				return i;
		}
		return -1;
	};
	for (auto const& difference : differences)
	{
		// Changed objects which are missing in the target are to be added.
		if (difference.before || !difference.after)
			continue;
		if (target.getNumParts() == 1 && other.getNumParts() == 1)
			break;
		if (find_part(difference.part_name) < 0)
		{
			auto const index = target.getNumParts();
			target.addPart(new MapPart(difference.part_name, &target), std::size_t(index));
			undo_step->push(new MapPartUndoStep(&target, MapPartUndoStep::RemoveMapPart, index));
		}
	}
	
	for (int p = 0; p < target.getNumParts(); ++p)
	{
		auto* part = target.getPart(std::size_t(p));
		std::unordered_map<const Object*, const Object*> replacements;  // to nullptr if deleted
		for (auto const& difference : differences)
		{
			if (difference.before)
				replacements[difference.before] = difference.after;
		}
		
		// The indices must not change before all replacements are done.
		std::vector<int> to_be_deleted;
		std::vector<int> to_be_replaced;
		for (int i = 0; i < part->getNumObjects(); ++i)
		{
			auto const replacement = replacements.find(part->getObject(i));
			if (replacement != end(replacements))
				(replacement->second ? to_be_replaced : to_be_deleted).push_back(i);
		}
		if (!to_be_replaced.empty())
		{
			auto* step = new ReplaceObjectsUndoStep(&target);
			step->setPartIndex(p);
			for (auto i : to_be_replaced)
			{
				auto* object = part->getObject(i);
				if (target.isObjectSelected(object))
					target.removeObjectFromSelection(object, false);
				auto* new_object = copy_object(replacements[object]);
				step->addObject(i, object);
				part->setObject(new_object, i, false);
			}
			undo_step->push(step);
		}
		
		auto* add_step = new DeleteObjectsUndoStep(&target);
		add_step->setPartIndex(p);
		for (auto const& difference : differences)
		{
			if (difference.before || !difference.after)
				continue;
			auto const part_index = find_part(difference.part_name);
			if (part_index != p && !(part_index < 0 && p == 0))
				continue;
			add_step->addObject(part->getNumObjects());
			part->addObject(copy_object(difference.after));
		}
		if (add_step->isEmpty())
			delete add_step;
		else
			undo_step->push(add_step);
		
		if (!to_be_deleted.empty())
		{
			auto* step = new AddObjectsUndoStep(&target);
			step->setPartIndex(p);
			// Undo adds the objects in reverse order.
			for (auto it = to_be_deleted.rbegin(); it != to_be_deleted.rend(); ++it)
			{
				auto* object = part->getObject(*it);
				if (target.isObjectSelected(object))
					target.removeObjectFromSelection(object, false);
				step->addObject(*it, object);
				part->releaseObject(*it);
			}
			undo_step->push(step);
		}
	}
	
	if (undo_step->getNumSubSteps() == 0)
		return {};
	target.setObjectsDirty();
	return std::unique_ptr<UndoStep>(std::move(undo_step));
}


}  // namespace OpenOrienteering
