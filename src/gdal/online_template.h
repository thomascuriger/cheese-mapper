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

#ifndef OPENORIENTEERING_ONLINE_TEMPLATE_H
#define OPENORIENTEERING_ONLINE_TEMPLATE_H

#include <memory>
#include <vector>

#include <QtGlobal>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QRectF>
#include <QString>
#include <QTransform>

#include "templates/template.h"

class QByteArray;
class QPainter;
class QWidget;

namespace OpenOrienteering {

class Map;


/**
 * A background map which loads the visible section from an online service.
 * 
 * The template file is a small text file which contains the name of a GDAL
 * source, such as returned by RasterTools::tileSource().
 * 
 * The images are loaded in background threads, as square tiles which are
 * aligned to the axes of the map's projected coordinate reference system.
 */
class OnlineTemplate : public Template
{
Q_OBJECT
public:
	/// Identifies a tile. The size of a pixel is 2^level units of the CRS.
	struct TileKey
	{
		int level;
		int x;
		int y;
		
		friend bool operator==(const TileKey& lhs, const TileKey& rhs)
		{
			return lhs.level == rhs.level && lhs.x == rhs.x && lhs.y == rhs.y;
		}
		friend uint qHash(const TileKey& key, uint seed = 0)
		{
			return ::qHash(quint64(quint32(key.x)) << 32 | quint32(key.y), seed) ^ uint(key.level * 7919);
		}
	};
	
	static constexpr int tile_size = 256;
	static const char* fileExtension() { return "onlinemap"; }
	
	/** Creates the template file. */
	static bool saveSource(const QString& path, const QString& source);
	
	OnlineTemplate(const QString& path, Map* map);
	~OnlineTemplate() override;
	
	const char* getTemplateType() const override;
	bool isRasterGraphics() const override;
	bool canChangeTemplateGeoreferenced() const override;
	
	bool preLoadSetup(QWidget* dialog_parent) override;
	bool postLoadSetup(QWidget* dialog_parent, bool& out_center_in_view) override;
	
	/**
	 * Draws the tiles which are already loaded, and requests the missing ones.
	 * 
	 * When not drawing on the screen, waits for all tiles.
	 */
	void drawTemplate(QPainter* painter, const QRectF& clip_rect, double scale, bool on_screen, qreal opacity) const override;
	
	/** Returns the bounding box of the map objects, because the actual map might cover the whole world. */
	QRectF calculateTemplateBoundingBox() const override;
	QRectF getTemplateExtent() const override;
	
	void setTemplateAreaDirty() override;
	bool hasAlpha() const override;
	
	/** Returns true while tiles are being loaded. */
	bool isLoading() const;
	
	/** The projected area which is covered by the tile. The y axis points up. */
	static QRectF tileRect(const TileKey& key);
	
	/** Returns the keys of the tiles which cover the area, starting in the center. */
	static std::vector<TileKey> tilesFor(const QRectF& projected_extent, int level);
	
protected:
	OnlineTemplate(const OnlineTemplate& proto);
	OnlineTemplate* duplicate() const override;
	
	bool loadTemplateFileImpl() override;
	void unloadTemplateFileImpl() override;
	
private:
	struct Loader;
	struct Tile
	{
		QImage image;          ///< This is null if loading failed.
		qint64 last_use = 0;   ///< Sequence number
		qint64 failed_at = 0;  ///< Time in ms
	};
	
	/** Moves the finished tiles from the loader to the cache. */
	void takeFinishedTiles();
	
	/** Drops all tiles if the map's CRS has changed. */
	void checkCrs() const;
	
	void drawTile(QPainter* painter, const TileKey& key, const QTransform& projected_to_map) const;
	
	void limitCache() const;
	
	QString source;
	std::shared_ptr<Loader> loader;
	mutable QString crs_spec;
	mutable QHash<TileKey, Tile> tiles;
	mutable qint64 sequence_number = 0;
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_ONLINE_TEMPLATE_H
