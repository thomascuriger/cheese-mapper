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

#include "point_cloud.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <utility>
#include <vector>

#ifdef MAPPER_USE_LASZIP
#  include <istream>
#  include <streambuf>
#  include <laszip/laszip_api.h>
#endif

#include <cpl_conv.h>
#include <cpl_error.h>
#include <cpl_string.h>
#include <cpl_vsi.h>
#include <gdal.h>
#include <gdal_alg.h>
#include <ogr_core.h>
#include <ogr_spatialref.h>
#include <ogr_srs_api.h>

#include <QtEndian>
#include <QCoreApplication>
#include <QFile>
#include <QLatin1String>

#include "gdal/gdal_manager.h"


namespace OpenOrienteering {

namespace PointCloud {

namespace {

struct Translation
{
	Q_DECLARE_TR_FUNCTIONS(OpenOrienteering::PointCloud)
};


template <class T>
T readValue(const char* data)
{
	return qFromLittleEndian<T>(data);
}

template <>
double readValue<double>(const char* data)
{
	auto const bits = qFromLittleEndian<quint64>(data);
	double value;
	std::memcpy(&value, &bits, sizeof value);
	return value;
}


struct FileCloser
{
	void operator()(VSILFILE* file) const { VSIFCloseL(file); }
};
using File = std::unique_ptr<VSILFILE, FileCloser>;


struct DatasetDeleter
{
	void operator()(void* dataset) const { GDALClose(dataset); }
};
using Dataset = std::unique_ptr<void, DatasetDeleter>;


#ifdef MAPPER_USE_LASZIP

/**
 * An input buffer for standard streams which gets the data from a GDAL file.
 */
class FileBuffer : public std::streambuf
{
public:
	explicit FileBuffer(VSILFILE* file) : file(file), buffer(1 << 16) {}
	
protected:
	int_type underflow() override
	{
		if (gptr() == egptr())
		{
			auto const count = VSIFReadL(buffer.data(), 1, buffer.size(), file);
			setg(buffer.data(), buffer.data(), buffer.data() + count);
			if (count == 0)
				return traits_type::eof();
		}
		return traits_type::to_int_type(*gptr());
	}
	
	pos_type seekoff(off_type offset, std::ios_base::seekdir direction, std::ios_base::openmode mode) override
	{
		if (direction == std::ios_base::cur)
		{
			auto const current = off_type(VSIFTellL(file)) - off_type(egptr() - gptr());
			if (offset == 0)
				return pos_type(current);
			return seekpos(pos_type(current + offset), mode);
		}
		if (direction == std::ios_base::end)
		{
			VSIFSeekL(file, 0, SEEK_END);
			offset += off_type(VSIFTellL(file));
		}
		return seekpos(pos_type(offset), mode);
	}
	
	pos_type seekpos(pos_type position, std::ios_base::openmode /*mode*/) override
	{
		setg(buffer.data(), buffer.data(), buffer.data());
		if (off_type(position) < 0 || VSIFSeekL(file, vsi_l_offset(off_type(position)), SEEK_SET) != 0)
			return pos_type(off_type(-1));
		return position;
	}
	
private:
	VSILFILE* file;
	std::vector<char> buffer;
};

#endif

}  // namespace



struct Reader::Private
{
	File file;
	QByteArray crs;
	QRectF extent;
	double scale[3];
	double offset[3];
	quint64 num_points = 0;
	quint64 position = 0;
	std::size_t record_length = 0;
	int format = 0;
	bool error = false;
	
	std::vector<char> buffer;
	std::size_t buffer_pos = 0;
	std::size_t buffer_size = 0;
	
#ifdef MAPPER_USE_LASZIP
	std::unique_ptr<FileBuffer> stream_buffer;
	std::unique_ptr<std::istream> stream;
	laszip_POINTER laszip = nullptr;
	laszip_point* laszip_data = nullptr;
	bool laszip_open = false;
#endif
	
	~Private()
	{
#ifdef MAPPER_USE_LASZIP
		if (laszip_open)
			laszip_close_reader(laszip);
		if (laszip)
			laszip_destroy(laszip);
#endif
	}
	
	void readCrs(const char* user_id, int record_id, const QByteArray& data)
	{
		if (qstrncmp(user_id, "LASF_Projection", 16) != 0)
			return;
		if (record_id == 2112)
		{
			// Well-known text
			crs = data.left(int(qstrnlen(data.constData(), uint(data.size()))));
		}
		else if (record_id == 34735 && crs.isEmpty())
		{
			// GeoTIFF keys: Four numbers for each entry
			for (int i = 8; i + 8 <= data.size(); i += 8)
			{
				auto const key      = readValue<quint16>(data.constData() + i);
				auto const location = readValue<quint16>(data.constData() + i + 2);
				auto const value    = readValue<quint16>(data.constData() + i + 6);
				constexpr auto projected_crs_key = 3072;
				constexpr auto user_defined = 32767;
				if (key == projected_crs_key && location == 0 && value > 0 && value < user_defined)
					crs = "EPSG:" + QByteArray::number(value);
			}
		}
	}
};


Reader::Reader() = default;

Reader::~Reader() = default;


bool Reader::open(const QString& path, QString* error)
{
	GdalManager();
	d = std::make_unique<Private>();
	d->file.reset(VSIFOpenL(path.toUtf8(), "rb"));
	if (!d->file)
	{
		*error = Translation::tr("Cannot open file:\n%1").arg(path);
		return false;
	}
	
	auto const invalid_file = [error, &path]() {
		*error = Translation::tr("This is not a valid LAS or LAZ file:\n%1").arg(path);
		return false;
	};
	
	constexpr std::size_t min_header_size = 227;
	constexpr std::size_t max_header_size = 375;
	char header[max_header_size] = {};
	auto const size = VSIFReadL(header, 1, max_header_size, d->file.get());
	if (size < min_header_size || std::memcmp(header, "LASF", 4) != 0)
		return invalid_file();
	
	auto const version_minor = int(header[25]);
	auto const header_size = readValue<quint16>(header + 94);
	auto const data_offset = readValue<quint32>(header + 96);
	auto const num_records = readValue<quint32>(header + 100);
	auto const is_compressed = (quint8(header[104]) & 0xc0) != 0;
	d->format = quint8(header[104]) & 0x3f;
	d->record_length = readValue<quint16>(header + 105);
	d->num_points = readValue<quint32>(header + 107);
	auto const has_extension = version_minor >= 4 && header_size >= max_header_size && size == max_header_size;
	if (has_extension)
		d->num_points = readValue<quint64>(header + 247);
	for (int i = 0; i < 3; ++i)
	{
		d->scale[i]  = readValue<double>(header + 131 + 8 * i);
		d->offset[i] = readValue<double>(header + 155 + 8 * i);
	}
	auto const max_x = readValue<double>(header + 179);
	auto const min_x = readValue<double>(header + 187);
	auto const max_y = readValue<double>(header + 195);
	auto const min_y = readValue<double>(header + 203);
	d->extent = QRectF(min_x, min_y, max_x - min_x, max_y - min_y);
	
	auto const min_record_length = d->format < 6 ? 20u : 30u;
	if (header_size < min_header_size || d->format > 10 || d->record_length < min_record_length
	    || !(max_x >= min_x) || !(max_y >= min_y)
	    || !std::isfinite(max_x - min_x) || !std::isfinite(max_y - min_y))
		return invalid_file();
	
	// Variable length records. Only the coordinate reference system is needed.
	auto offset = vsi_l_offset(header_size);
	for (quint32 i = 0; i < num_records; ++i)
	{
		char record[54];
		if (offset + sizeof record > data_offset
		    || VSIFSeekL(d->file.get(), offset, SEEK_SET) != 0
		    || VSIFReadL(record, 1, sizeof record, d->file.get()) != sizeof record)
			break;
		auto const length = readValue<quint16>(record + 20);
		QByteArray data(length, 0);
		if (VSIFReadL(data.data(), 1, length, d->file.get()) != length)
			break;
		d->readCrs(record + 2, readValue<quint16>(record + 18), data);
		offset += sizeof record + length;
	}
	if (has_extension && d->crs.isEmpty() && !path.startsWith(QLatin1String("/vsi")))
	{
		// Extended variable length records at the end of the file
		offset = readValue<quint64>(header + 235);
		auto const num_extended_records = readValue<quint32>(header + 243);
		for (quint32 i = 0; i < num_extended_records; ++i)
		{
			char record[60];
			if (VSIFSeekL(d->file.get(), offset, SEEK_SET) != 0
			    || VSIFReadL(record, 1, sizeof record, d->file.get()) != sizeof record)
				break;
			auto const length = readValue<quint64>(record + 20);
			constexpr quint64 max_length = 1000000;
			if (length <= max_length)
			{
				QByteArray data(int(length), 0);
				if (VSIFReadL(data.data(), 1, std::size_t(length), d->file.get()) != length)
					break;
				d->readCrs(record + 2, readValue<quint16>(record + 18), data);
			}
			offset += sizeof record + length;
		}
	}
	
	if (is_compressed)
	{
#ifdef MAPPER_USE_LASZIP
		VSIFSeekL(d->file.get(), 0, SEEK_SET);
		d->stream_buffer = std::make_unique<FileBuffer>(d->file.get());
		d->stream = std::make_unique<std::istream>(d->stream_buffer.get());
		laszip_BOOL compressed = 0;
		if (laszip_create(&d->laszip) != 0)
			return invalid_file();
		if (laszip_open_reader_stream(d->laszip, *d->stream, &compressed) != 0)
			return invalid_file();
		d->laszip_open = true;
		if (laszip_get_point_pointer(d->laszip, &d->laszip_data) != 0)
			return invalid_file();
#else
		*error = Translation::tr("This program is built without support for compressed point clouds (LAZ). Convert the file to LAS format.");
		return false;
#endif
	}
	else
	{
		if (VSIFSeekL(d->file.get(), data_offset, SEEK_SET) != 0)
			return invalid_file();
		constexpr std::size_t records_per_block = 8192;
		d->buffer.resize(d->record_length * records_per_block);
	}
	return true;
}


bool Reader::read(Point& point)
{
	while (d->position < d->num_points && !d->error)
	{
		qint32 raw[3];
		auto deleted = false;
#ifdef MAPPER_USE_LASZIP
		if (d->laszip)
		{
			if (laszip_read_point(d->laszip) != 0)
			{
				d->error = true;
				return false;
			}
			auto const& data = *d->laszip_data;
			raw[0] = data.X;
			raw[1] = data.Y;
			raw[2] = data.Z;
			if (d->format < 6)
			{
				point.classification = data.classification;
				deleted = data.withheld_flag;
			}
			else
			{
				point.classification = data.extended_classification;
				deleted = data.extended_classification_flags & 4;
			}
		}
		else
#endif
		{
			if (d->buffer_pos + d->record_length > d->buffer_size)
			{
				d->buffer_size = VSIFReadL(d->buffer.data(), 1, d->buffer.size(), d->file.get());
				d->buffer_pos = 0;
				if (d->buffer_size < d->record_length)
				{
					d->error = true;
					return false;
				}
			}
			auto const* data = d->buffer.data() + d->buffer_pos;
			d->buffer_pos += d->record_length;
			for (int i = 0; i < 3; ++i)
				raw[i] = readValue<qint32>(data + 4 * i);
			if (d->format < 6)
			{
				auto const flags = quint8(data[15]);
				point.classification = flags & 0x1f;
				deleted = flags & 0x80;
			}
			else
			{
				point.classification = quint8(data[16]);
				deleted = quint8(data[15]) & 4;
			}
		}
		++d->position;
		if (deleted)
			continue;
		
		point.x = raw[0] * d->scale[0] + d->offset[0];
		point.y = raw[1] * d->scale[1] + d->offset[1];
		point.z = raw[2] * d->scale[2] + d->offset[2];
		return true;
	}
	return false;
}


bool Reader::hasError() const
{
	return d->error;
}

QRectF Reader::extent() const
{
	return d->extent;
}

QByteArray Reader::crs() const
{
	return d->crs;
}

quint64 Reader::numPoints() const
{
	return d->num_points;
}

quint64 Reader::position() const
{
	return d->position;
}



bool supportsCompression()
{
#ifdef MAPPER_USE_LASZIP
	return true;
#else
	return false;
#endif
}


QStringList expandArchives(const QStringList& paths)
{
	QStringList result;
	for (auto const& path : paths)
	{
		if (!path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive))
		{
			result.push_back(path);
			continue;
		}
		GdalManager();
		auto const archive = QString(QLatin1String("/vsizip/{") + path + QLatin1Char('}'));
		auto** files = VSIReadDirRecursive(archive.toUtf8());
		for (int i = 0; i < CSLCount(files); ++i)
		{
			auto const name = QString::fromUtf8(files[i]);
			if (name.endsWith(QLatin1String(".las"), Qt::CaseInsensitive) || name.endsWith(QLatin1String(".laz"), Qt::CaseInsensitive))
				result.push_back(archive + QLatin1Char('/') + name);
		}
		CSLDestroy(files);
	}
	return result;
}



namespace {

constexpr auto no_data = -9999.0f;


/// The common properties of all rasters
struct Grid
{
	int width;
	int height;
	double left;
	double top;
	double cell_size;
	QByteArray wkt;
	
	std::size_t size() const { return std::size_t(width) * std::size_t(height); }
	
	/// Returns false if the point is outside.
	bool find(const Point& point, std::size_t& index) const
	{
		auto const x = std::floor((point.x - left) / cell_size);
		auto const y = std::floor((top - point.y) / cell_size);
		if (!(x >= 0 && y >= 0 && x < width && y < height))
			return false;
		index = std::size_t(y) * std::size_t(width) + std::size_t(x);
		return true;
	}
};


Dataset createRaster(const Grid& grid, const char* driver, const QString& path, int bands, GDALDataType type)
{
	char** options = nullptr;
	if (qstrcmp(driver, "GTiff") == 0)
	{
		options = CSLAddString(options, "COMPRESS=DEFLATE");
		if (bands == 3)
			options = CSLAddString(options, "PHOTOMETRIC=RGB");
	}
	Dataset dataset { GDALCreate(GDALGetDriverByName(driver), path.toUtf8(), grid.width, grid.height, bands, type, options) };
	CSLDestroy(options);
	if (dataset)
	{
		double geo_transform[6] = { grid.left, grid.cell_size, 0, grid.top, 0, -grid.cell_size };
		GDALSetGeoTransform(dataset.get(), geo_transform);
		if (!grid.wkt.isEmpty())
			GDALSetProjection(dataset.get(), grid.wkt);
	}
	return dataset;
}


/// Closes the file, and checks for errors.
bool finishRaster(Dataset dataset, bool success, const QString& path, QString* error)
{
	auto const valid = bool(dataset) && success;
	dataset.reset();
	if (valid && CPLGetLastErrorType() != CE_Failure)
		return true;
	*error = Translation::tr("Cannot save file\n%1:\n%2").arg(path, QString::fromUtf8(CPLGetLastErrorMsg()));
	if (path.startsWith(QLatin1String("/vsi")))
		VSIUnlink(path.toUtf8());
	else
		QFile::remove(path);
	return false;
}


bool writeElevations(const Grid& grid, const QString& path, std::vector<float>& values, QString* error)
{
	CPLErrorReset();
	auto dataset = createRaster(grid, "GTiff", path, 1, GDT_Float32);
	auto success = bool(dataset);
	if (success)
	{
		auto* band = GDALGetRasterBand(dataset.get(), 1);
		GDALSetRasterNoDataValue(band, double(no_data));
		success = GDALRasterIO(band, GF_Write, 0, 0, grid.width, grid.height, values.data(), grid.width, grid.height, GDT_Float32, 0, 0) == CE_None;
	}
	return finishRaster(std::move(dataset), success, path, error);
}


/// Fills gaps, e.g. below buildings and dense vegetation.
bool fillGaps(const Grid& grid, std::vector<float>& values, double max_distance)
{
	auto dataset = createRaster(grid, "MEM", {}, 1, GDT_Float32);
	if (!dataset)
		return false;
	auto* band = GDALGetRasterBand(dataset.get(), 1);
	GDALSetRasterNoDataValue(band, double(no_data));
	auto const transfer = [&](GDALRWFlag direction) {
		return GDALRasterIO(band, direction, 0, 0, grid.width, grid.height, values.data(), grid.width, grid.height, GDT_Float32, 0, 0) == CE_None;
	};
	return transfer(GF_Write)
	       && GDALFillNodata(band, nullptr, max_distance / grid.cell_size, 0, 0, nullptr, nullptr, nullptr) == CE_None
	       && transfer(GF_Read);
}


/// Returns the elevation, interpolated from the centers of the four next cells.
double elevationAt(const Grid& grid, const std::vector<float>& terrain, const Point& point)
{
	auto const x = qBound(0.0, (point.x - grid.left) / grid.cell_size - 0.5, double(grid.width - 1));
	auto const y = qBound(0.0, (grid.top - point.y) / grid.cell_size - 0.5, double(grid.height - 1));
	auto const x0 = std::min(int(x), grid.width - 2);
	auto const y0 = std::min(int(y), grid.height - 2);
	auto const* first = terrain.data() + std::size_t(y0) * std::size_t(grid.width) + std::size_t(x0);
	auto const* second = first + grid.width;
	if (first[0] == no_data || first[1] == no_data || second[0] == no_data || second[1] == no_data)
		return std::numeric_limits<double>::quiet_NaN();
	auto const dx = x - x0;
	auto const dy = y - y0;
	return (1 - dy) * ((1 - dx) * double(first[0]) + dx * double(first[1]))
	       + dy * ((1 - dx) * double(second[0]) + dx * double(second[1]));
}


/// Replaces each value by the sum of the values in a square window.
void sumWindow(const Grid& grid, std::vector<quint32>& values, int radius)
{
	if (radius < 1)
		return;
	auto const sum_lines = [&](int lines, int length, std::size_t line_step, std::size_t step) {
		std::vector<quint32> line(static_cast<std::size_t>(length));
		for (int i = 0; i < lines; ++i)
		{
			auto* first = values.data() + std::size_t(i) * line_step;
			for (int k = 0; k < length; ++k)
				line[std::size_t(k)] = first[std::size_t(k) * step];
			quint32 sum = 0;
			for (int k = 0; k < std::min(radius, length); ++k)
				sum += line[std::size_t(k)];
			for (int k = 0; k < length; ++k)
			{
				if (k + radius < length)
					sum += line[std::size_t(k + radius)];
				if (k - radius - 1 >= 0)
					sum -= line[std::size_t(k - radius - 1)];
				first[std::size_t(k) * step] = sum;
			}
		}
	};
	sum_lines(grid.height, grid.width, std::size_t(grid.width), 1);
	sum_lines(grid.width, grid.height, 1, std::size_t(grid.width));
}


/**
 * Finds steep cells.
 * 
 * Interpolated elevations are not reliable. So there must be measurements for
 * the cell and for most of its neighbours.
 */
std::vector<bool> findCliffs(const Grid& grid, const std::vector<float>& terrain, const std::vector<bool>& measured, const Options& options)
{
	constexpr auto min_measured = 6;
	std::vector<bool> cliffs(grid.size());
	auto const min_gradient = std::tan(qBound(0.0, options.cliff_angle, 89.0) * M_PI / 180);
	auto const width = std::size_t(grid.width);
	for (int y = 1; y + 1 < grid.height; ++y)
	{
		for (int x = 1; x + 1 < grid.width; ++x)
		{
			auto const index = std::size_t(y) * width + std::size_t(x);
			if (!measured[index])
				continue;
			auto num_measured = 0;
			auto lowest = terrain[index];
			auto highest = terrain[index];
			for (auto row : { index - width, index, index + width })
			{
				auto const range = std::minmax({ terrain[row - 1], terrain[row], terrain[row + 1] });
				lowest = std::min(lowest, range.first);
				highest = std::max(highest, range.second);
				num_measured += int(measured[row - 1]) + int(measured[row]) + int(measured[row + 1]);
			}
			if (num_measured < min_measured || lowest == no_data || double(highest - lowest) < options.cliff_height)
				continue;
			auto const dx = double(terrain[index + 1] - terrain[index - 1]) / (2 * grid.cell_size);
			auto const dy = double(terrain[index + width] - terrain[index - width]) / (2 * grid.cell_size);
			cliffs[index] = std::hypot(dx, dy) >= min_gradient;
		}
	}
	return cliffs;
}


/// Calls the function for all points in all files.
template <class Function>
bool forEachPoint(const QStringList& paths, quint64 num_points, double progress_start, double progress_end,
                  const RasterTools::ProgressFunction& progress, QString* error, Function function)
{
	quint64 done = 0;
	for (auto const& path : paths)
	{
		Reader reader;
		if (!reader.open(path, error))
			return false;
		Point point;
		quint32 counter = 0;
		while (reader.read(point))
		{
			function(point);
			if (++counter % 200000 == 0 && progress
			    && !progress(progress_start + (progress_end - progress_start) * double(done + reader.position()) / double(num_points)))
			{
				*error = Translation::tr("Canceled.");
				return false;
			}
		}
		if (reader.hasError())
		{
			*error = Translation::tr("The file is damaged or incomplete:\n%1").arg(path);
			return false;
		}
		done += reader.numPoints();
	}
	return true;
}


/// Returns the CRS as WKT, without vertical component.
QByteArray toWkt(const QByteArray& definition)
{
	OGRSpatialReference srs;
	if (definition.isEmpty() || srs.SetFromUserInput(definition) != OGRERR_NONE)
		return {};
	srs.StripVertical();
	char* wkt = nullptr;
	srs.exportToWkt(&wkt);
	auto const result = QByteArray(wkt);
	CPLFree(wkt);
	return result;
}

}  // namespace



bool process(const QStringList& paths, const Options& options, const Output& output, const RasterTools::ProgressFunction& progress, QString* error)
{
	if (paths.isEmpty() || !(options.cell_size > 0))
	{
		*error = Translation::tr("There are no point clouds.");
		return false;
	}
	
	// Determine the grid
	QRectF extent;
	QByteArray crs;
	quint64 num_points = 0;
	for (auto const& path : paths)
	{
		Reader reader;
		if (!reader.open(path, error))
			return false;
		if (num_points == 0)
		{
			crs = reader.crs();
			extent = reader.extent();
		}
		else if (reader.crs() != crs)
		{
			*error = Translation::tr("The files use different coordinate reference systems.");
			return false;
		}
		// Not using QRectF::united() because it skips empty rectangles.
		auto const other = reader.extent();
		extent = QRectF(QPointF(std::min(extent.left(), other.left()), std::min(extent.top(), other.top())),
		                QPointF(std::max(extent.right(), other.right()), std::max(extent.bottom(), other.bottom())));
		num_points += reader.numPoints();
	}
	
	Grid grid;
	grid.cell_size = options.cell_size;
	grid.wkt = toWkt(crs.isEmpty() ? options.default_crs.toUtf8() : crs);
	grid.left = std::floor(extent.left() / grid.cell_size) * grid.cell_size;
	grid.top = (std::floor(extent.bottom() / grid.cell_size) + 1) * grid.cell_size;
	auto const width = std::floor((extent.right() - grid.left) / grid.cell_size) + 1;
	auto const height = std::floor((grid.top - extent.top()) / grid.cell_size) + 1;
	if (num_points == 0 || width < 3 || height < 3)
	{
		*error = Translation::tr("There are no points, or the area is too small.");
		return false;
	}
	constexpr auto max_cells = 0.5 * double(RasterTools::max_pixels);
	if (width * height > max_cells)
	{
		*error = Translation::tr("The image would be too large. Choose fewer files or larger pixels.");
		return false;
	}
	grid.width = int(width);
	grid.height = int(height);
	
	try
	{
		// First pass: Average elevation of the ground
		std::vector<float> terrain(grid.size(), no_data);
		std::vector<bool> measured(grid.size());
		{
			std::vector<double> sum(grid.size());
			std::vector<quint32> count(grid.size());
			auto const success = forEachPoint(paths, num_points, 0, 0.45, progress, error, [&](const Point& point) {
				std::size_t index;
				if (point.classification == Ground && grid.find(point, index))
				{
					sum[index] += point.z;
					++count[index];
				}
			});
			if (!success)
				return false;
			auto has_ground = false;
			for (std::size_t i = 0; i < grid.size(); ++i)
			{
				if (count[i] > 0)
				{
					terrain[i] = float(sum[i] / count[i]);
					measured[i] = true;
					has_ground = true;
				}
			}
			if (!has_ground)
			{
				*error = Translation::tr("The points on the ground are not marked in this point cloud. It needs to be classified first.");
				return false;
			}
		}
		constexpr auto max_gap = 100.0;
		if (!fillGaps(grid, terrain, max_gap))
		{
			*error = Translation::tr("Not enough free memory.");
			return false;
		}
		if (!output.terrain_path.isEmpty() && !writeElevations(grid, output.terrain_path, terrain, error))
			return false;
		if (output.height_path.isEmpty() && output.feature_path.isEmpty())
			return true;
		
		// Second pass: Height of the other points above the ground
		std::vector<float> surface(output.height_path.isEmpty() ? 0 : grid.size(), no_data);
		auto const feature_size = output.feature_path.isEmpty() ? 0 : grid.size();
		std::vector<quint32> near_ground(feature_size);
		std::vector<quint32> undergrowth(feature_size);
		std::vector<quint32> canopy(feature_size);
		std::vector<quint32> buildings(feature_size);
		std::vector<quint32> water(feature_size);
		auto const success = forEachPoint(paths, num_points, 0.45, 0.9, progress, error, [&](const Point& point) {
			std::size_t index;
			if (point.classification == LowNoise || point.classification == HighNoise || !grid.find(point, index))
				return;
			if (!surface.empty())
				surface[index] = std::max(surface[index], float(point.z));
			if (feature_size == 0)
				return;
			switch (point.classification)
			{
			case Ground:
				++near_ground[index];
				break;
			case Building:
				++buildings[index];
				break;
			case Water:
				++water[index];
				break;
			case Bridge:
				break;
			default:
				{
					auto const height = point.z - elevationAt(grid, terrain, point);
					if (std::isnan(height))
						break;
					if (height < options.undergrowth_min)
						++near_ground[index];
					else if (height <= options.undergrowth_max)
						++undergrowth[index];
					else
						++canopy[index];
				}
			}
		});
		if (!success)
			return false;
		
		if (!output.height_path.isEmpty())
		{
			auto const terrain_path = QStringLiteral("/vsimem/openorienteering-terrain.tif");
			auto const surface_path = QStringLiteral("/vsimem/openorienteering-surface.tif");
			auto const height_success = writeElevations(grid, terrain_path, terrain, error)
			                            && writeElevations(grid, surface_path, surface, error)
			                            && RasterTools::createHeightImage(surface_path, terrain_path, output.height_path, options.max_height, {}, error);
			VSIUnlink(terrain_path.toUtf8());
			VSIUnlink(surface_path.toUtf8());
			if (!height_success)
				return false;
		}
		
		if (!output.feature_path.isEmpty())
		{
			auto const cliffs = findCliffs(grid, terrain, measured, options);
			// Single points are not significant.
			auto const radius = std::max(1, qRound(2 / grid.cell_size));
			for (auto* values : { &near_ground, &undergrowth, &canopy })
				sumWindow(grid, *values, radius);
			
			std::vector<unsigned char> pixels(3 * grid.size());
			for (std::size_t i = 0; i < grid.size(); ++i)
			{
				auto const low = near_ground[i] + undergrowth[i];
				auto const density = low > 0 ? double(undergrowth[i]) / low : 0.0;
				constexpr quint32 min_points = 4;
				auto color = FeatureColor::forest;
				if (cliffs[i])
					color = FeatureColor::cliff;
				else if (buildings[i] > 0)
					color = FeatureColor::building;
				else if (water[i] > 0)
					color = FeatureColor::water;
				else if (low >= min_points && density >= 0.6)
					color = FeatureColor::dense[2];
				else if (low >= min_points && density >= 0.4)
					color = FeatureColor::dense[1];
				else if (low >= min_points && density >= 0.2)
					color = FeatureColor::dense[0];
				else if (low >= min_points && canopy[i] < 0.1 * low)
					color = FeatureColor::open_land;
				pixels[i] = quint8(color >> 16);
				pixels[i + grid.size()] = quint8(color >> 8);
				pixels[i + 2 * grid.size()] = quint8(color);
			}
			CPLErrorReset();
			auto dataset = createRaster(grid, "GTiff", output.feature_path, 3, GDT_Byte);
			auto const write_success = dataset
			                           && GDALDatasetRasterIO(dataset.get(), GF_Write, 0, 0, grid.width, grid.height, pixels.data(),
			                                                  grid.width, grid.height, GDT_Byte, 3, nullptr, 0, 0, 0) == CE_None;
			if (!finishRaster(std::move(dataset), write_success, output.feature_path, error))
				return false;
		}
	}
	catch (std::bad_alloc&)
	{
		*error = Translation::tr("Not enough free memory.");
		return false;
	}
	return true;
}


}  // namespace PointCloud

}  // namespace OpenOrienteering
