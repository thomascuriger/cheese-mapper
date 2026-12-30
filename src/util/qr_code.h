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

#ifndef OPENORIENTEERING_QR_CODE_H
#define OPENORIENTEERING_QR_CODE_H

#include <cstddef>
#include <vector>

#include <QByteArray>

namespace OpenOrienteering {

/**
 * A QR code (ISO/IEC 18004) with error correction level M.
 * 
 * The data is stored in byte mode. The versions 1 to 10 are supported.
 */
class QrCode
{
public:
	/** The maximum number of bytes. */
	static constexpr int max_length = 213;
	
	/**
	 * Creates the QR code.
	 * 
	 * \param mask The mask pattern (0..7), or -1 for the best one.
	 */
	explicit QrCode(const QByteArray& data, int mask = -1);
	
	/** Returns false if there is no data, or if it is too long. */
	bool isValid() const { return size_ > 0; }
	
	/** Returns the number of rows and columns. */
	int size() const { return size_; }
	
	/** Returns true if the module is dark. */
	bool isDark(int x, int y) const { return modules[index(x, y)]; }
	
private:
	std::size_t index(int x, int y) const { return std::size_t(y) * std::size_t(size_) + std::size_t(x); }
	void setFunctionModule(int x, int y, bool dark);
	void drawFunctionPatterns(int version);
	void drawFormat(int mask);
	void drawCodewords(const std::vector<unsigned char>& codewords);
	void applyMask(int mask);
	int penalty() const;
	
	int size_ = 0;
	std::vector<bool> modules;
	std::vector<bool> is_function;
};


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_QR_CODE_H
