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

#include "qr_code.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <type_traits>

namespace OpenOrienteering {

namespace {

using Bytes = std::vector<unsigned char>;

struct VersionInfo
{
	int codewords;     ///< Total number of codewords
	int num_blocks;    ///< Number of blocks at level M
	int ecc_length;    ///< Error correction codewords per block at level M
	int alignment[3];  ///< Positions of alignment patterns, terminated by 0
};

constexpr VersionInfo versions[] = {
    {  26, 1, 10, {  0,  0,  0 } },
    {  44, 1, 16, {  6, 18,  0 } },
    {  70, 1, 26, {  6, 22,  0 } },
    { 100, 2, 18, {  6, 26,  0 } },
    { 134, 2, 24, {  6, 30,  0 } },
    { 172, 4, 16, {  6, 34,  0 } },
    { 196, 4, 18, {  6, 22, 38 } },
    { 242, 4, 22, {  6, 24, 42 } },
    { 292, 5, 22, {  6, 26, 46 } },
    { 346, 5, 26, {  6, 28, 50 } },
};

constexpr int dataLength(const VersionInfo& info)
{
	return info.codewords - info.num_blocks * info.ecc_length;
}


/// Multiplication in GF(2^8) modulo 0x11D
unsigned char multiply(unsigned char x, unsigned char y)
{
	int z = 0;
	for (int i = 7; i >= 0; --i)
	{
		z = (z << 1) ^ ((z >> 7) * 0x11D);
		z ^= ((y >> i) & 1) * x;
	}
	return static_cast<unsigned char>(z);
}

Bytes generatorPolynomial(int degree)
{
	Bytes result(std::size_t(degree), 0);
	result.back() = 1;
	unsigned char root = 1;
	for (int i = 0; i < degree; ++i)
	{
		for (std::size_t j = 0; j < result.size(); ++j)
		{
			result[j] = multiply(result[j], root);
			if (j + 1 < result.size())
				result[j] = static_cast<unsigned char>(result[j] ^ result[j + 1]);
		}
		root = multiply(root, 2);
	}
	return result;
}

Bytes remainder(const Bytes& data, const Bytes& generator)
{
	Bytes result(generator.size(), 0);
	for (auto byte : data)
	{
		auto const factor = static_cast<unsigned char>(byte ^ result.front());
		result.erase(begin(result));
		result.push_back(0);
		for (std::size_t i = 0; i < result.size(); ++i)
			result[i] = static_cast<unsigned char>(result[i] ^ multiply(generator[i], factor));
	}
	return result;
}


/// Splits the data into blocks, and interleaves the blocks.
Bytes addErrorCorrection(const Bytes& data, const VersionInfo& info)
{
	auto const num_short_blocks = info.num_blocks - info.codewords % info.num_blocks;
	auto const short_length = info.codewords / info.num_blocks - info.ecc_length;
	auto const generator = generatorPolynomial(info.ecc_length);
	std::vector<Bytes> blocks;
	std::vector<Bytes> ecc_blocks;
	auto pos = begin(data);
	for (int i = 0; i < info.num_blocks; ++i)
	{
		auto const next = pos + (short_length + (i < num_short_blocks ? 0 : 1));
		blocks.emplace_back(pos, next);
		ecc_blocks.push_back(remainder(blocks.back(), generator));
		pos = next;
	}
	
	Bytes result;
	result.reserve(std::size_t(info.codewords));
	for (std::size_t i = 0; i <= std::size_t(short_length); ++i)
	{
		for (auto const& block : blocks)
		{
			if (i < block.size())
				result.push_back(block[i]);
		}
	}
	for (std::size_t i = 0; i < std::size_t(info.ecc_length); ++i)
	{
		for (auto const& block : ecc_blocks)
			result.push_back(block[i]);
	}
	return result;
}

}  // namespace


QrCode::QrCode(const QByteArray& data, int mask)
{
	if (data.isEmpty())
		return;
	
	// Find the smallest version
	auto version = 0;
	auto length_bits = 8;
	for (int i = 1; i <= int(std::extent<decltype(versions)>::value) && !version; ++i)
	{
		length_bits = i < 10 ? 8 : 16;
		if (4 + length_bits + 8 * data.length() <= 8 * dataLength(versions[i - 1]))
			version = i;
	}
	if (!version)
		return;
	
	// Create the bit stream: mode, length, data, terminator, padding
	auto const& info = versions[version - 1];
	std::vector<bool> bits;
	auto const append = [&bits](unsigned value, int count) {
		for (int i = count - 1; i >= 0; --i)
			bits.push_back((value >> i) & 1u);
	};
	append(0x4, 4);
	append(unsigned(data.length()), length_bits);
	for (auto c : data)
		append(static_cast<unsigned char>(c), 8);
	auto const capacity = std::size_t(8 * dataLength(info));
	append(0, int(std::min(std::size_t(4), capacity - bits.size())));
	append(0, int((8 - bits.size() % 8) % 8));
	for (unsigned pad = 0xEC; bits.size() < capacity; pad ^= 0xEC ^ 0x11)
		append(pad, 8);
	Bytes bytes(bits.size() / 8, 0);
	for (std::size_t i = 0; i < bits.size(); ++i)
		bytes[i / 8] = static_cast<unsigned char>(bytes[i / 8] | ((bits[i] ? 1 : 0) << (7 - i % 8)));
	
	size_ = 17 + 4 * version;
	modules.assign(std::size_t(size_ * size_), false);
	is_function = modules;
	drawFunctionPatterns(version);
	drawCodewords(addErrorCorrection(bytes, info));
	
	if (mask < 0 || mask > 7)
	{
		auto best_penalty = std::numeric_limits<int>::max();
		for (int i = 0; i < 8; ++i)
		{
			applyMask(i);
			drawFormat(i);
			auto const current = penalty();
			if (current < best_penalty)
			{
				mask = i;
				best_penalty = current;
			}
			applyMask(i);  // reverts the mask
		}
	}
	applyMask(mask);
	drawFormat(mask);
}


void QrCode::setFunctionModule(int x, int y, bool dark)
{
	modules[index(x, y)] = dark;
	is_function[index(x, y)] = true;
}


void QrCode::drawFunctionPatterns(int version)
{
	// Timing patterns
	for (int i = 0; i < size_; ++i)
	{
		setFunctionModule(6, i, i % 2 == 0);
		setFunctionModule(i, 6, i % 2 == 0);
	}
	
	// Finder patterns, including separators
	auto const draw_finder = [this](int center_x, int center_y) {
		for (int y = center_y - 4; y <= center_y + 4; ++y)
		{
			for (int x = center_x - 4; x <= center_x + 4; ++x)
			{
				if (x < 0 || y < 0 || x >= size_ || y >= size_)
					continue;
				auto const distance = std::max(std::abs(x - center_x), std::abs(y - center_y));
				setFunctionModule(x, y, distance != 2 && distance != 4);
			}
		}
	};
	draw_finder(3, 3);
	draw_finder(size_ - 4, 3);
	draw_finder(3, size_ - 4);
	
	// Alignment patterns, except at the finder patterns
	auto const& alignment = versions[version - 1].alignment;
	for (auto center_y : alignment)
	{
		for (auto center_x : alignment)
		{
			if (!center_x || !center_y
			    || (center_x == 6 && center_y == 6)
			    || (center_x == 6 && center_y == size_ - 7)
			    || (center_x == size_ - 7 && center_y == 6))
				continue;
			for (int y = -2; y <= 2; ++y)
			{
				for (int x = -2; x <= 2; ++x)
					setFunctionModule(center_x + x, center_y + y, std::max(std::abs(x), std::abs(y)) != 1);
			}
		}
	}
	
	// Reserve the format modules
	drawFormat(0);
	
	// Version information
	if (version >= 7)
	{
		auto rem = version;
		for (int i = 0; i < 12; ++i)
			rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
		auto const bits = (version << 12) | rem;
		for (int i = 0; i < 18; ++i)
		{
			auto const dark = ((bits >> i) & 1) != 0;
			auto const a = size_ - 11 + i % 3;
			auto const b = i / 3;
			setFunctionModule(a, b, dark);
			setFunctionModule(b, a, dark);
		}
	}
}


void QrCode::drawFormat(int mask)
{
	// The bits of level M are 00.
	auto rem = mask;
	for (int i = 0; i < 10; ++i)
		rem = (rem << 1) ^ ((rem >> 9) * 0x537);
	auto const bits = ((mask << 10) | rem) ^ 0x5412;
	auto const bit = [bits](int i) { return ((bits >> i) & 1) != 0; };
	
	for (int i = 0; i <= 5; ++i)
		setFunctionModule(8, i, bit(i));
	setFunctionModule(8, 7, bit(6));
	setFunctionModule(8, 8, bit(7));
	setFunctionModule(7, 8, bit(8));
	for (int i = 9; i < 15; ++i)
		setFunctionModule(14 - i, 8, bit(i));
	
	for (int i = 0; i < 8; ++i)
		setFunctionModule(size_ - 1 - i, 8, bit(i));
	for (int i = 8; i < 15; ++i)
		setFunctionModule(8, size_ - 15 + i, bit(i));
	setFunctionModule(8, size_ - 8, true);
}


void QrCode::drawCodewords(const std::vector<unsigned char>& codewords)
{
	std::size_t i = 0;
	for (int right = size_ - 1; right >= 1; right -= 2)
	{
		if (right == 6)
			right = 5;
		for (int vertical = 0; vertical < size_; ++vertical)
		{
			for (int x : { right, right - 1 })
			{
				auto const upward = ((right + 1) & 2) == 0;
				auto const y = upward ? size_ - 1 - vertical : vertical;
				if (!is_function[index(x, y)] && i < codewords.size() * 8)
				{
					modules[index(x, y)] = ((codewords[i / 8] >> (7 - i % 8)) & 1) != 0;
					++i;
				}
			}
		}
	}
}


void QrCode::applyMask(int mask)
{
	for (int y = 0; y < size_; ++y)
	{
		for (int x = 0; x < size_; ++x)
		{
			auto invert = false;
			switch (mask)
			{
			case 0:  invert = (x + y) % 2 == 0;                    break;
			case 1:  invert = y % 2 == 0;                          break;
			case 2:  invert = x % 3 == 0;                          break;
			case 3:  invert = (x + y) % 3 == 0;                    break;
			case 4:  invert = (x / 3 + y / 2) % 2 == 0;            break;
			case 5:  invert = x * y % 2 + x * y % 3 == 0;          break;
			case 6:  invert = (x * y % 2 + x * y % 3) % 2 == 0;    break;
			case 7:  invert = ((x + y) % 2 + x * y % 3) % 2 == 0;  break;
			}
			if (invert && !is_function[index(x, y)])
				modules[index(x, y)] = !modules[index(x, y)];
		}
	}
}


int QrCode::penalty() const
{
	auto result = 0;
	auto dark_count = 0;
	for (auto const horizontal : { true, false })
	{
		for (int i = 0; i < size_; ++i)
		{
			auto const dark = [&](int k) { return horizontal ? isDark(k, i) : isDark(i, k); };
			
			// Runs of the same color
			auto run = 1;
			for (int k = 1; k <= size_; ++k)
			{
				if (k < size_ && dark(k) == dark(k - 1))
				{
					++run;
					continue;
				}
				if (run >= 5)
					result += run - 2;
				run = 1;
			}
			
			// Patterns which look like finder patterns
			for (int k = 0; k + 11 <= size_; ++k)
			{
				auto pattern = 0;
				for (int n = 0; n < 11; ++n)
					pattern = (pattern << 1) | (dark(k + n) ? 1 : 0);
				if (pattern == 0x5D0 || pattern == 0x05D)
					result += 40;
			}
		}
	}
	
	for (int y = 0; y < size_; ++y)
	{
		for (int x = 0; x < size_; ++x)
		{
			auto const dark = isDark(x, y);
			dark_count += dark ? 1 : 0;
			if (x + 1 < size_ && y + 1 < size_
			    && isDark(x + 1, y) == dark && isDark(x, y + 1) == dark && isDark(x + 1, y + 1) == dark)
				result += 3;
		}
	}
	
	// Deviation from 50 percent
	auto const total = size_ * size_;
	return result + 10 * (std::abs(dark_count * 20 - total * 10) / total);
}


}  // namespace OpenOrienteering
