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

#include "raster_tools.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <new>
#include <utility>

#include <cpl_conv.h>
#include <cpl_error.h>
#include <cpl_string.h>
#include <cpl_vsi.h>
#include <gdal.h>
#include <gdal_alg.h>
#include <gdal_utils.h>
#include <gdalwarper.h>
#include <gdal_version.h>
#include <ogr_api.h>
#include <ogr_core.h>
#include <ogr_srs_api.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QFile>
#include <QLatin1String>
#include <QPointF>
#include <QTransform>

#include "core/georeferencing.h"
#include "core/map_coord.h"
#include "core/objects/object.h"
#include "gdal/gdal_manager.h"


namespace OpenOrienteering {

namespace RasterTools {

namespace {

struct Translation
{
	Q_DECLARE_TR_FUNCTIONS(OpenOrienteering::RasterTools)
};


struct DatasetDeleter
{
	void operator()(void* dataset) const { GDALClose(dataset); }
};
using Dataset = std::unique_ptr<void, DatasetDeleter>;

struct SrsDeleter
{
	void operator()(void* srs) const { OSRDestroySpatialReference(srs); }
};
using Srs = std::unique_ptr<void, SrsDeleter>;

struct TransformationDeleter
{
	void operator()(void* transformation) const { OCTDestroyCoordinateTransformation(transformation); }
};
using Transformation = std::unique_ptr<void, TransformationDeleter>;


/// A list of command line arguments for the GDAL utility functions
class Arguments
{
public:
	Arguments(std::initializer_list<const char*> args)
	{
		for (auto const* arg : args)
			add(arg);
	}
	~Arguments() { CSLDestroy(list); }
	Arguments(const Arguments&) = delete;
	Arguments& operator=(const Arguments&) = delete;
	
	void add(const char* arg) { list = CSLAddString(list, arg); }
	void addNumber(double value) { add(QByteArray::number(value, 'f', 6).constData()); }
	char** get() { return list; }
	
private:
	char** list = nullptr;
};


int CPL_STDCALL progressCallback(double complete, const char* /*message*/, void* data)
{
	auto const& progress = *static_cast<const ProgressFunction*>(data);
	return !progress || progress(complete);
}

void* progressData(const ProgressFunction& progress)
{
	return const_cast<ProgressFunction*>(&progress);
}


void setError(QString* error, const QString& message)
{
	auto const details = QString::fromUtf8(CPLGetLastErrorMsg());
	*error = details.isEmpty() ? message : QString(message + QLatin1Char('\n') + details);
}


Dataset openRaster(const QString& path, QString* error)
{
	GdalManager();  // Registers the drivers.
	CPLErrorReset();
	Dataset dataset { GDALOpenEx(path.toUtf8(), GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, nullptr, nullptr) };
	if (!dataset)
		setError(error, Translation::tr("Cannot open the raster data."));
	return dataset;
}


Srs makeSrs(const QByteArray& definition)
{
	Srs srs { OSRNewSpatialReference(nullptr) };
	if (definition.isEmpty() || OSRSetFromUserInput(srs.get(), definition) != OGRERR_NONE)
		return {};
#if GDAL_VERSION_MAJOR >= 3
	OSRSetAxisMappingStrategy(srs.get(), OAMS_TRADITIONAL_GIS_ORDER);
#endif
	return srs;
}


bool isGeographic(const Dataset& dataset)
{
	auto const srs = makeSrs(GDALGetProjectionRef(dataset.get()));
	return srs && OSRIsGeographic(srs.get());
}


/// Deletes incomplete output.
bool finishOutput(Dataset output, bool success, const QString& output_path, QString* error)
{
	auto const valid = bool(output) && success;
	output.reset();  // Flushes the data.
	if (valid && CPLGetLastErrorType() != CE_Failure)
		return true;
	setError(error, Translation::tr("Cannot create the image."));
	QFile::remove(output_path);
	return false;
}


/// A terrain model in memory
struct Elevations
{
	int width  = 0;
	int height = 0;
	std::vector<float> values;
	double no_data = -9999;
	
	bool isValid(float value) const { return !std::isnan(value) && double(value) != no_data; }
};


bool readElevations(const Dataset& dataset, Elevations& out, QString* error)
{
	out.width = GDALGetRasterXSize(dataset.get());
	out.height = GDALGetRasterYSize(dataset.get());
	if (GDALGetRasterCount(dataset.get()) < 1 || out.width < 2 || out.height < 2)
	{
		*error = Translation::tr("The file does not contain a terrain model.");
		return false;
	}
	
	try
	{
		out.values.resize(std::size_t(out.width) * std::size_t(out.height));
	}
	catch (std::bad_alloc&)
	{
		*error = Translation::tr("Not enough free memory.");
		return false;
	}
	
	auto* band = GDALGetRasterBand(dataset.get(), 1);
	auto has_no_data = 0;
	auto const no_data = GDALGetRasterNoDataValue(band, &has_no_data);
	if (GDALRasterIO(band, GF_Read, 0, 0, out.width, out.height, out.values.data(), out.width, out.height, GDT_Float32, 0, 0) >= CE_Failure)
	{
		setError(error, Translation::tr("Cannot read the terrain model."));
		return false;
	}
	
	// Use a well-defined value which is the same in float and double.
	for (auto& value : out.values)
	{
		if (std::isnan(value) || (has_no_data && value == float(no_data)))
			value = float(out.no_data);
	}
	return true;
}


/// Applies a 1-2-1 filter in one direction.
void smooth(Elevations& elevations, bool horizontal)
{
	auto const lines  = horizontal ? elevations.height : elevations.width;
	auto const length = horizontal ? elevations.width : elevations.height;
	auto const step   = std::size_t(horizontal ? 1 : elevations.width);
	auto const line_step = std::size_t(horizontal ? elevations.width : 1);
	std::vector<float> line(static_cast<std::size_t>(length));
	for (int i = 0; i < lines; ++i)
	{
		auto* const first = elevations.values.data() + std::size_t(i) * line_step;
		for (int k = 0; k < length; ++k)
			line[std::size_t(k)] = first[std::size_t(k) * step];
		for (int k = 0; k < length; ++k)
		{
			auto const value = line[std::size_t(k)];
			if (!elevations.isValid(value))
				continue;
			// Missing neighbours are replaced by linear extrapolation, 
			// in order to preserve even slopes at the border.
			auto const has_prev = k > 0 && elevations.isValid(line[std::size_t(k - 1)]);
			auto const has_next = k + 1 < length && elevations.isValid(line[std::size_t(k + 1)]);
			if (has_prev && has_next)
				first[std::size_t(k) * step] = 0.25f * line[std::size_t(k - 1)] + 0.5f * value + 0.25f * line[std::size_t(k + 1)];
		}
	}
}


Dataset createMemoryDataset(Elevations& elevations, const Dataset& original)
{
	Dataset dataset { GDALCreate(GDALGetDriverByName("MEM"), "", elevations.width, elevations.height, 1, GDT_Float32, nullptr) };
	if (!dataset)
		return {};
	
	double geo_transform[6];
	if (GDALGetGeoTransform(original.get(), geo_transform) == CE_None)
		GDALSetGeoTransform(dataset.get(), geo_transform);
	auto* band = GDALGetRasterBand(dataset.get(), 1);
	GDALSetRasterNoDataValue(band, elevations.no_data);
	if (GDALRasterIO(band, GF_Write, 0, 0, elevations.width, elevations.height, elevations.values.data(), elevations.width, elevations.height, GDT_Float32, 0, 0) >= CE_Failure)
		return {};
	return dataset;
}


bool processDem(const Dataset& dem, const char* mode, const QString& output_path, Arguments& arguments, const ProgressFunction& progress, QString* error)
{
	if (isGeographic(dem))
	{
		// The horizontal unit is degree, the vertical unit is meter.
		arguments.add("-s");
		arguments.add("111120");
	}
	auto* options = GDALDEMProcessingOptionsNew(arguments.get(), nullptr);
	GDALDEMProcessingOptionsSetProgress(options, progressCallback, progressData(progress));
	CPLErrorReset();
	auto usage_error = 0;
	Dataset output { GDALDEMProcessing(output_path.toUtf8(), dem.get(), mode, nullptr, options, &usage_error) };
	GDALDEMProcessingOptionsFree(options);
	return finishOutput(std::move(output), !usage_error, output_path, error);
}


QString placeholderUrl(QString url)
{
	url.replace(QLatin1String("{z}"), QLatin1String("${z}"));
	url.replace(QLatin1String("{x}"), QLatin1String("${x}"));
	url.replace(QLatin1String("{y}"), QLatin1String("${y}"));
	return url.toHtmlEscaped();
}

/// Common settings for Web Mercator.
QString webMercatorSource(const QString& service, const QString& size, int bands)
{
	return QLatin1String("<GDAL_WMS>") + service
	       + QLatin1String("<DataWindow><UpperLeftX>-20037508.34</UpperLeftX><UpperLeftY>20037508.34</UpperLeftY>"
	                       "<LowerRightX>20037508.34</LowerRightX><LowerRightY>-20037508.34</LowerRightY>")
	       + size
	       + QLatin1String("</DataWindow><Projection>EPSG:3857</Projection>"
	                       "<BlockSizeX>256</BlockSizeX><BlockSizeY>256</BlockSizeY><BandsCount>")
	       + QString::number(bands)
	       + QLatin1String("</BandsCount><Timeout>30</Timeout><UserAgent>GDAL</UserAgent>"
	                       "<ZeroBlockHttpCodes>204,404</ZeroBlockHttpCodes></GDAL_WMS>");
}

}  // namespace



std::vector<std::unique_ptr<PathObject>> createContours(
        const QString& dem_path,
        const Georeferencing& georef,
        const ContourOptions& options,
        const ProgressFunction& progress,
        QString* error )
{
	std::vector<std::unique_ptr<PathObject>> contours;
	
	if (georef.getState() != Georeferencing::Geospatial)
	{
		*error = Translation::tr("The map must be georeferenced.");
		return contours;
	}
	if (!(options.interval > 0) || !options.symbol)
	{
		*error = Translation::tr("Invalid parameters.");
		return contours;
	}
	
	auto const dem = openRaster(dem_path, error);
	if (!dem)
		return contours;
	
	double geo_transform[6];
	if (GDALGetGeoTransform(dem.get(), geo_transform) != CE_None)
	{
		*error = Translation::tr("The terrain model is not georeferenced.");
		return contours;
	}
	
	// Coordinate transformation, only if the terrain model defines a CRS
	auto const map_srs = makeSrs(georef.getProjectedCRSSpec().toUtf8());
	auto const dem_srs = makeSrs(GDALGetProjectionRef(dem.get()));
	Transformation transformation;
	if (dem_srs)
	{
		if (map_srs)
			transformation.reset(OCTNewCoordinateTransformation(dem_srs.get(), map_srs.get()));
		if (!transformation)
		{
			setError(error, Translation::tr("Cannot transform the coordinates of the terrain model."));
			return contours;
		}
	}
	
	Elevations elevations;
	if (!readElevations(dem, elevations, error))
		return contours;
	for (int i = 0; i < options.smoothing; ++i)
	{
		smooth(elevations, true);
		smooth(elevations, false);
	}
	auto const smooth_dem = createMemoryDataset(elevations, dem);
	
	// Vector data in memory. The driver was merged into "MEM" in GDAL 3.11.
	auto* driver = GDALGetDriverByName("Memory");
	if (!driver)
		driver = GDALGetDriverByName("MEM");
	Dataset vector_data { GDALCreate(driver, "", 0, 0, 0, GDT_Unknown, nullptr) };
	auto* layer = vector_data ? GDALDatasetCreateLayer(vector_data.get(), "contours", nullptr, wkbLineString, nullptr) : nullptr;
	if (!smooth_dem || !layer)
	{
		setError(error, Translation::tr("Not enough free memory."));
		return contours;
	}
	auto* field = OGR_Fld_Create("ele", OFTReal);
	OGR_L_CreateField(layer, field, true);
	OGR_Fld_Destroy(field);
	
	Arguments contour_options {
		QByteArray("LEVEL_INTERVAL=" + QByteArray::number(options.interval, 'f', 6)).constData(),
		"ELEV_FIELD=0",
		QByteArray("NODATA=" + QByteArray::number(elevations.no_data, 'f', 1)).constData()
	};
	CPLErrorReset();
	if (GDALContourGenerateEx(GDALGetRasterBand(smooth_dem.get(), 1), layer, contour_options.get(), progressCallback, progressData(progress)) != CE_None)
	{
		setError(error, Translation::tr("Cannot create the contour lines."));
		return contours;
	}
	
	OGR_L_ResetReading(layer);
	while (auto* feature = OGR_L_GetNextFeature(layer))
	{
		auto const elevation = OGR_F_GetFieldAsDouble(feature, 0);
		auto* geometry = OGR_F_GetGeometryRef(feature);
		auto const transformed = geometry && (!transformation || OGR_G_Transform(geometry, transformation.get()) == OGRERR_NONE);
		auto const num_points = transformed ? OGR_G_GetPointCount(geometry) : 0;
		
		MapCoordVector coords;
		coords.reserve(std::size_t(num_points));
		for (int i = 0; i < num_points; ++i)
		{
			auto const coord = georef.toMapCoords(QPointF(OGR_G_GetX(geometry, i), OGR_G_GetY(geometry, i)));
			if (coords.empty() || !coords.back().isPositionEqualTo(coord))
				coords.push_back(coord);
		}
		OGR_F_Destroy(feature);
		
		if (coords.size() < 2)
			continue;
		if (coords.size() > 3 && coords.front().isPositionEqualTo(coords.back()))
			coords.back().setClosePoint(true);
		
		auto const number = qRound64(elevation / options.interval);
		auto const is_index = options.index_every > 0 && number % options.index_every == 0;
		auto const* symbol = (is_index && options.index_symbol) ? options.index_symbol : options.symbol;
		auto contour = std::make_unique<PathObject>(symbol, std::move(coords));
		contour->update();
		if (contour->getPaperLength() < options.min_length)
			continue;
		
		if (options.tolerance > 0)
			contour->simplify(nullptr, options.tolerance);
		if (options.curves)
			contour->convertToCurves();
		contour->setTag(QStringLiteral("ele"), QString::number(elevation));
		contours.push_back(std::move(contour));
	}
	
	if (contours.empty())
		*error = Translation::tr("There are no contour lines for this terrain model and interval.");
	return contours;
}



std::vector<float> sampleElevations(
        const QString& dem_path,
        const Georeferencing& georef,
        const QRectF& map_extent,
        const QSize& size,
        QString* error )
{
	if (georef.getState() != Georeferencing::Geospatial)
	{
		*error = Translation::tr("The map must be georeferenced.");
		return {};
	}
	auto const dem = openRaster(dem_path, error);
	if (!dem)
		return {};
	double geo_transform[6];
	double inverse[6];
	if (GDALGetGeoTransform(dem.get(), geo_transform) != CE_None || !GDALInvGeoTransform(geo_transform, inverse))
	{
		*error = Translation::tr("The terrain model is not georeferenced.");
		return {};
	}
	auto const map_srs = makeSrs(georef.getProjectedCRSSpec().toUtf8());
	auto const dem_srs = makeSrs(GDALGetProjectionRef(dem.get()));
	Transformation transformation;
	if (dem_srs)
	{
		if (map_srs)
			transformation.reset(OCTNewCoordinateTransformation(map_srs.get(), dem_srs.get()));
		if (!transformation)
		{
			setError(error, Translation::tr("Cannot transform the coordinates of the terrain model."));
			return {};
		}
	}
	
	Elevations elevations;
	if (!readElevations(dem, elevations, error))
		return {};
	// Noise would be regarded as climb.
	for (int i = 0; i < 2; ++i)
	{
		smooth(elevations, true);
		smooth(elevations, false);
	}
	
	auto const width = std::size_t(size.width());
	std::vector<float> result(width * std::size_t(size.height()), std::numeric_limits<float>::quiet_NaN());
	std::vector<double> x(width);
	std::vector<double> y(width);
	auto has_data = false;
	for (int row = 0; row < size.height(); ++row)
	{
		auto const map_y = map_extent.top() + (row + 0.5) * map_extent.height() / size.height();
		for (std::size_t i = 0; i < width; ++i)
		{
			auto const map_x = map_extent.left() + (double(i) + 0.5) * map_extent.width() / size.width();
			auto const coord = georef.toProjectedCoords(MapCoordF(map_x, map_y));
			x[i] = coord.x();
			y[i] = coord.y();
		}
		if (transformation)
			OCTTransform(transformation.get(), int(width), x.data(), y.data(), nullptr);
		for (std::size_t i = 0; i < width; ++i)
		{
			// Bilinear interpolation between the centers of the pixels
			auto const pixel_x = inverse[0] + x[i] * inverse[1] + y[i] * inverse[2] - 0.5;
			auto const pixel_y = inverse[3] + x[i] * inverse[4] + y[i] * inverse[5] - 0.5;
			if (!(pixel_x >= 0 && pixel_y >= 0 && pixel_x < elevations.width - 1 && pixel_y < elevations.height - 1))
				continue;
			auto const dx = pixel_x - std::floor(pixel_x);
			auto const dy = pixel_y - std::floor(pixel_y);
			auto const* first = elevations.values.data() + std::size_t(pixel_y) * std::size_t(elevations.width) + std::size_t(pixel_x);
			auto const* second = first + elevations.width;
			if (!elevations.isValid(first[0]) || !elevations.isValid(first[1]) || !elevations.isValid(second[0]) || !elevations.isValid(second[1]))
				continue;
			result[std::size_t(row) * width + i] = float((1 - dy) * ((1 - dx) * double(first[0]) + dx * double(first[1]))
			                                             + dy * ((1 - dx) * double(second[0]) + dx * double(second[1])));
			has_data = true;
		}
	}
	if (!has_data)
	{
		*error = Translation::tr("The terrain model does not cover this section of the map.");
		return {};
	}
	return result;
}



bool createHillshade(const QString& dem_path, const QString& output_path, const ProgressFunction& progress, QString* error)
{
	auto const dem = openRaster(dem_path, error);
	if (!dem)
		return false;
	Arguments arguments { "-of", "GTiff", "-compute_edges", "-multidirectional", "-co", "COMPRESS=DEFLATE" };
	return processDem(dem, "hillshade", output_path, arguments, progress, error);
}



bool createSlopeImage(const QString& dem_path, const QString& output_path, double max_angle, const ProgressFunction& progress, QString* error)
{
	auto const dem = openRaster(dem_path, error);
	if (!dem)
		return false;
	
	auto const slope_path = QStringLiteral("/vsimem/openorienteering-slope.tif");
	Arguments arguments { "-of", "GTiff", "-compute_edges" };
	auto success = processDem(dem, "slope", slope_path, arguments, progress, error);
	if (success)
	{
		Dataset slope = openRaster(slope_path, error);
		Arguments scale_arguments { "-of", "GTiff", "-ot", "Byte", "-co", "COMPRESS=DEFLATE", "-a_nodata", "none", "-scale", "0" };
		scale_arguments.addNumber(max_angle);
		scale_arguments.add("255");
		scale_arguments.add("0");
		auto* options = GDALTranslateOptionsNew(scale_arguments.get(), nullptr);
		CPLErrorReset();
		auto usage_error = 0;
		Dataset output { slope ? GDALTranslate(output_path.toUtf8(), slope.get(), options, &usage_error) : nullptr };
		GDALTranslateOptionsFree(options);
		success = finishOutput(std::move(output), !usage_error, output_path, error);
	}
	VSIUnlink(slope_path.toUtf8());
	return success;
}



bool createHeightImage(const QString& surface_path, const QString& terrain_path, const QString& output_path, double max_height, const ProgressFunction& progress, QString* error)
{
	auto const surface = openRaster(surface_path, error);
	if (!surface)
		return false;
	auto const terrain = openRaster(terrain_path, error);
	if (!terrain)
		return false;
	
	Elevations surface_heights;
	if (!readElevations(surface, surface_heights, error))
		return false;
	double geo_transform[6];
	if (GDALGetGeoTransform(surface.get(), geo_transform) != CE_None || !(max_height > 0))
	{
		*error = Translation::tr("The surface model is not georeferenced.");
		return false;
	}
	
	// Adjust the terrain model to the grid of the surface model
	auto const width = surface_heights.width;
	auto const height = surface_heights.height;
	Elevations empty;
	empty.width = width;
	empty.height = height;
	empty.values.assign(surface_heights.values.size(), float(empty.no_data));
	auto const adjusted = createMemoryDataset(empty, surface);
	if (!adjusted)
	{
		setError(error, Translation::tr("Not enough free memory."));
		return false;
	}
	GDALSetProjection(adjusted.get(), GDALGetProjectionRef(surface.get()));
	CPLErrorReset();
	if (GDALReprojectImage(terrain.get(), nullptr, adjusted.get(), nullptr, GRA_Bilinear, 0, 0, progressCallback, progressData(progress), nullptr) != CE_None)
	{
		setError(error, Translation::tr("Cannot read the terrain model."));
		return false;
	}
	Elevations terrain_heights;
	if (!readElevations(adjusted, terrain_heights, error))
		return false;
	
	CPLErrorReset();
	Arguments creation_options { "COMPRESS=DEFLATE", "PHOTOMETRIC=RGB" };
	Dataset output { GDALCreate(GDALGetDriverByName("GTiff"), output_path.toUtf8(), width, height, 3, GDT_Byte, creation_options.get()) };
	auto success = bool(output);
	if (success)
	{
		GDALSetGeoTransform(output.get(), geo_transform);
		GDALSetProjection(output.get(), GDALGetProjectionRef(surface.get()));
	}
	constexpr double darkest[3] = { 0, 70, 20 };
	std::vector<unsigned char> line(static_cast<std::size_t>(width));
	for (int band = 0; band < 3 && success; ++band)
	{
		for (int y = 0; y < height && success; ++y)
		{
			for (int x = 0; x < width; ++x)
			{
				auto const index = std::size_t(y) * std::size_t(width) + std::size_t(x);
				auto const top = surface_heights.values[index];
				auto const bottom = terrain_heights.values[index];
				auto ratio = 0.0;
				if (surface_heights.isValid(top) && terrain_heights.isValid(bottom))
					ratio = qBound(0.0, double(top - bottom) / max_height, 1.0);
				line[std::size_t(x)] = static_cast<unsigned char>(qRound(255 + ratio * (darkest[band] - 255)));
			}
			success = GDALRasterIO(GDALGetRasterBand(output.get(), band + 1), GF_Write, 0, y, width, 1, line.data(), width, 1, GDT_Byte, 0, 0) == CE_None;
		}
	}
	return finishOutput(std::move(output), success, output_path, error);
}



QString tileSource(const QString& url_template, int max_zoom)
{
	auto const service = QString(QLatin1String("<Service name=\"TMS\"><ServerUrl>") + placeholderUrl(url_template) + QLatin1String("</ServerUrl></Service>"));
	auto const size = QString(QLatin1String("<TileLevel>") + QString::number(max_zoom) + QLatin1String("</TileLevel>"
	                          "<TileCountX>1</TileCountX><TileCountY>1</TileCountY><YOrigin>top</YOrigin>"));
	return webMercatorSource(service, size, 3);
}


QString wmsSource(const QString& url, const QString& layers, const QString& image_format)
{
	auto server_url = url;
	if (!server_url.contains(QLatin1Char('?')))
		server_url += QLatin1Char('?');
	auto const service = QString(QLatin1String("<Service name=\"WMS\"><Version>1.1.1</Version><ServerUrl>") + server_url.toHtmlEscaped()
	                             + QLatin1String("</ServerUrl><SRS>EPSG:3857</SRS><ImageFormat>") + image_format.toHtmlEscaped()
	                             + QLatin1String("</ImageFormat><Layers>") + layers.toHtmlEscaped()
	                             + QLatin1String("</Layers><Styles></Styles></Service>"));
	// 256 * 2^22 pixels, i.e. less than 4 cm per pixel
	auto const size = QStringLiteral("<SizeX>1073741824</SizeX><SizeY>1073741824</SizeY>");
	return webMercatorSource(service, size, 3) .replace(QLatin1String("</BandsCount>"), QLatin1String("</BandsCount><OverviewCount>20</OverviewCount>"));
}



bool saveRasterSection(
        const QString& source,
        const QString& output_path,
        const QRectF& extent,
        const QString& crs_spec,
        double resolution,
        const ProgressFunction& progress,
        QString* error )
{
	if (extent.isEmpty() || !(resolution > 0) || crs_spec.isEmpty())
	{
		*error = Translation::tr("Invalid parameters.");
		return false;
	}
	auto const num_pixels = std::ceil(extent.width() / resolution) * std::ceil(extent.height() / resolution);
	if (num_pixels > double(max_pixels))
	{
		*error = Translation::tr("The image would be too large. Choose a smaller section or larger pixels.");
		return false;
	}
	
	auto const dataset = openRaster(source, error);
	if (!dataset)
		return false;
	
	// Note that the y axis of projected coordinates points up.
	Arguments arguments { "-of", "GTiff", "-co", "COMPRESS=DEFLATE", "-co", "TILED=YES", "-overwrite", "-r", "bilinear", "-t_srs" };
	arguments.add(crs_spec.toUtf8().constData());
	arguments.add("-te");
	arguments.addNumber(extent.left());
	arguments.addNumber(extent.top());
	arguments.addNumber(extent.right());
	arguments.addNumber(extent.bottom());
	arguments.add("-tr");
	arguments.addNumber(resolution);
	arguments.addNumber(resolution);
	auto* options = GDALWarpAppOptionsNew(arguments.get(), nullptr);
	GDALWarpAppOptionsSetProgress(options, progressCallback, progressData(progress));
	CPLErrorReset();
	auto usage_error = 0;
	auto* source_dataset = dataset.get();
	Dataset output { GDALWarp(output_path.toUtf8(), nullptr, 1, &source_dataset, options, &usage_error) };
	GDALWarpAppOptionsFree(options);
	return finishOutput(std::move(output), !usage_error, output_path, error);
}



bool georeferencePdf(const QString& path, const QSizeF& paper_size, const QTransform& paper_to_map, const Georeferencing& georef, QString* error)
{
	auto const srs = makeSrs(georef.getProjectedCRSSpec().toUtf8());
	if (georef.getState() != Georeferencing::Geospatial || !srs)
	{
		*error = Translation::tr("The map must be georeferenced.");
		return false;
	}
	
	GdalManager();  // Registers the drivers.
	CPLErrorReset();
	const char* const drivers[] = { "PDF", nullptr };
	Dataset pdf { GDALOpenEx(path.toUtf8(), GDAL_OF_RASTER | GDAL_OF_UPDATE, drivers, nullptr, nullptr) };
	if (!pdf || paper_size.isEmpty())
	{
		setError(error, Translation::tr("Cannot add georeferencing to the PDF file."));
		return false;
	}
	
	auto const width = GDALGetRasterXSize(pdf.get());
	auto const height = GDALGetRasterYSize(pdf.get());
	auto const project = [&](double x, double y) {
		return georef.toProjectedCoords(MapCoordF(paper_to_map.map(QPointF(x, y))));
	};
	auto const origin = project(0, 0);
	auto const right  = (project(paper_size.width(), 0) - origin) / width;
	auto const down   = (project(0, paper_size.height()) - origin) / height;
	double geo_transform[6] = { origin.x(), right.x(), down.x(), origin.y(), right.y(), down.y() };
	
	char* wkt = nullptr;
	OSRExportToWkt(srs.get(), &wkt);
	auto const success = GDALSetProjection(pdf.get(), wkt) == CE_None
	                     && GDALSetGeoTransform(pdf.get(), geo_transform) == CE_None;
	CPLFree(wkt);
	pdf.reset();  // Writes the data.
	if (!success || CPLGetLastErrorType() == CE_Failure)
	{
		setError(error, Translation::tr("Cannot add georeferencing to the PDF file."));
		return false;
	}
	return true;
}


}  // namespace RasterTools

}  // namespace OpenOrienteering
