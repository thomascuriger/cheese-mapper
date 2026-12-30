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

#ifndef OPENORIENTEERING_ROUTE_FINDER_H
#define OPENORIENTEERING_ROUTE_FINDER_H

#include <cstddef>
#include <functional>
#include <vector>

#include <QRectF>
#include <QSize>

#include "core/map_coord.h"

namespace OpenOrienteering {

class Map;
class Symbol;


/// The parameters of the route analysis
struct RouteOptions
{
	double cell_size    = 0.2;   ///< The size of the raster cells, in mm on the map
	double pace         = 300;   ///< The time for running 1 km on a road, in seconds
	double climb_factor = 10;    ///< The horizontal distance which takes the same time as a climb of 1 m
	int num_routes      = 3;     ///< The maximum number of alternatives for each leg
	double max_ratio    = 1.4;   ///< The maximum time of alternatives, relative to the fastest route
};


/// A possible route from one control to the next one
struct Route
{
	std::vector<MapCoordF> points;
	double length = 0;  ///< in meters
	double climb  = 0;  ///< in meters
	double time   = 0;  ///< in seconds
};


/**
 * Finds the fastest routes on the map.
 * 
 * The runnability is derived from the symbol numbers of the IOF specifications
 * for foot orienteering, i.e. ISOM 2017-2 and ISSprOM 2019. The previous
 * versions are supported, too. Other symbols are ignored.
 */
class RouteFinder
{
public:
	/// What to do with the objects of a symbol
	struct Runnability
	{
		enum Kind
		{
			Ignored,
			Ground,         ///< This area replaces the default runnability.
			Slow,           ///< This area reduces the speed.
			Obstacle,       ///< This line reduces the speed when crossing it.
			Water,          ///< This is impassable, but there may be bridges.
			Path,           ///< This improves the runnability.
			Barrier,        ///< This is impassable.
			Crossing,       ///< This is a passage through a barrier.
		};
		Kind kind;
		double speed;       ///< Relative to a road
	};
	
	/** The relative speed in areas without symbol, i.e. in the white forest */
	static constexpr double default_speed = 0.8;
	
	static Runnability runnability(const Symbol& symbol, bool is_sprint, bool is_old = false);
	
	/** Returns true if the map uses the symbols for sprint orienteering. */
	static bool isSprintMap(const Map& map);
	
	/** Returns true if the symbols have got the numbers of ISOM 2000 or ISSOM 2007. */
	static bool usesOldNumbers(const Map& map);
	
	/** Returns false if the symbol set is known to be for another discipline. */
	static bool isSupported(const Map& map);
	
	/** The maximum number of raster cells */
	static constexpr double max_cells = 16000000;
	
	/**
	 * Creates the runnability raster for a section of the map.
	 * 
	 * If the section is too large, the cells are enlarged.
	 */
	RouteFinder(const Map& map, const QRectF& extent, const RouteOptions& options);
	
	QSize size() const { return { width, height }; }
	
	/** The section of the map which is covered by the raster. */
	QRectF extent() const;
	
	/**
	 * Sets the elevation of the raster cells, in meters.
	 * 
	 * The vector's size must match the raster. Unknown elevations are NaN.
	 */
	void setElevations(std::vector<float> values);
	
	/** Returns the relative speed. This is 0 for impassable cells. */
	double speedAt(const MapCoordF& position) const;
	
	/**
	 * Returns the fastest route, and different alternatives.
	 * 
	 * The result is empty if there is no route.
	 * The function is_canceled gets called from time to time.
	 */
	std::vector<Route> findRoutes(const MapCoordF& from, const MapCoordF& to, const std::function<bool ()>& is_canceled = {}) const;
	
	/** Determines length, climb and time of a given route. The time is infinite if there are barriers. */
	Route evaluate(std::vector<MapCoordF> points) const;
	
private:
	struct Cell
	{
		int x;
		int y;
	};
	
	std::size_t index(int x, int y) const { return std::size_t(y) * std::size_t(width) + std::size_t(x); }
	bool contains(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
	Cell cellAt(const MapCoordF& position) const;
	MapCoordF center(Cell cell) const;
	bool findPassableCell(Cell& cell) const;
	
	/** The time in seconds for running from one cell to another one in a straight line. */
	double segmentTime(const MapCoordF& from, const MapCoordF& to, double* climb = nullptr) const;
	
	std::vector<Cell> search(Cell from, Cell to, const std::vector<float>& penalties, const std::function<bool ()>& is_canceled) const;
	Route makeRoute(const std::vector<Cell>& cells, const MapCoordF& from, const MapCoordF& to) const;
	
	RouteOptions options;
	double cell_size;        ///< in mm on the map
	double cell_meters;      ///< in reality
	MapCoordF origin;
	int width;
	int height;
	std::vector<unsigned char> speeds;  ///< in percent
	std::vector<float> elevations;      ///< empty if unknown
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_ROUTE_FINDER_H
