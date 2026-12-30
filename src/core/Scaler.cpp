/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "Scaler.h"

#include <string.h>

#include <algorithm>
#include <cmath>
#include <thread>

// Weights add up to 1 << kBits for each target pixel.
static const int kBits = 14;
static const int kOne = 1 << kBits;
// Below this many source pixels, starting threads costs more than it saves.
static const int64_t kPixelsPerThread = 400000;
static const int kMaxThreads = 4;


PixelRect
PixelRect::Union(const PixelRect& other) const
{
	if (IsEmpty())
		return other;
	if (other.IsEmpty())
		return *this;
	PixelRect result;
	result.x = std::min(x, other.x);
	result.y = std::min(y, other.y);
	result.width = std::max(x + width, other.x + other.width) - result.x;
	result.height = std::max(y + height, other.y + other.height) - result.y;
	return result;
}


PixelRect
PixelRect::Clipped(int maxWidth, int maxHeight) const
{
	PixelRect result;
	result.x = std::clamp(x, 0, maxWidth);
	result.y = std::clamp(y, 0, maxHeight);
	result.width = std::clamp(x + width, 0, maxWidth) - result.x;
	result.height = std::clamp(y + height, 0, maxHeight) - result.y;
	return result;
}


void
Scaler::Axis::Set(int source, int target)
{
	sourceSize = source;
	size = target;
	first.clear();
	offset.assign(1, 0);
	weights.clear();

	double step = (double)source / target;
	for (int i = 0; i < target; i++) {
		double start;
		double end;
		if (step > 1) {
			start = i * step;
			end = std::min((i + 1) * step, (double)source);
		} else {
			// A pixel-sized box around the center mixes the two nearest pixels.
			start = std::clamp((i + 0.5) * step - 0.5, 0.0, source - 1.0);
			end = start + 1;
		}
		int from = (int)start;
		int to = std::clamp((int)std::ceil(end), from + 1, source);
		first.push_back(from);
		int left = kOne;
		size_t largest = weights.size();
		for (int s = from; s < to; s++) {
			double cover = std::min<double>(s + 1, end) - std::max<double>(s,
				start);
			int weight = std::clamp((int)std::lround(cover / (end - start)
				* kOne), 0, left);
			left -= weight;
			weights.push_back(weight);
			if (weight > weights[largest])
				largest = weights.size() - 1;
		}
		weights[largest] += left;
		offset.push_back(weights.size());
	}
}


void
Scaler::Axis::Affected(int start, int length, int& result, int& count) const
{
	result = size;
	int last = -1;
	// A target pixel reaches at most two source pixels ahead of its own position.
	int guess = std::max(0, (int)((int64_t)(start - 2) * size / sourceSize) - 2);
	for (int i = guess; i < size; i++) {
		int taps = offset[i + 1] - offset[i];
		if (first[i] >= start + length)
			break;
		if (first[i] + taps > start) {
			result = std::min(result, i);
			last = i;
		}
	}
	count = last < 0 ? 0 : last - result + 1;
	if (count == 0)
		result = 0;
}


Scaler::Scaler()
{
}


void
Scaler::SetSizes(int sourceWidth, int sourceHeight, int width, int height)
{
	if (fX.sourceSize != sourceWidth || fX.size != width)
		fX.Set(sourceWidth, width);
	if (fY.sourceSize != sourceHeight || fY.size != height)
		fY.Set(sourceHeight, height);
}


PixelRect
Scaler::Affected(const PixelRect& source) const
{
	PixelRect clipped = source.Clipped(fX.sourceSize, fY.sourceSize);
	PixelRect result;
	if (clipped.IsEmpty())
		return result;
	fX.Affected(clipped.x, clipped.width, result.x, result.width);
	fY.Affected(clipped.y, clipped.height, result.y, result.height);
	return result;
}


void
Scaler::Scale(const uint32_t* source, size_t sourceStride, uint32_t* target,
	size_t targetStride, const PixelRect& wanted) const
{
	PixelRect area = wanted.Clipped(fX.size, fY.size);
	if (area.IsEmpty())
		return;

	if (fX.size == fX.sourceSize && fY.size == fY.sourceSize) {
		for (int y = area.y; y < area.y + area.height; y++) {
			memcpy((uint8_t*)target + y * targetStride + area.x * 4,
				(const uint8_t*)source + y * sourceStride + area.x * 4,
				area.width * 4);
		}
		return;
	}

	int64_t pixels = (int64_t)area.width * area.height
		* std::max<int64_t>(1, (int64_t)fX.sourceSize * fY.sourceSize
			/ ((int64_t)fX.size * fY.size));
	int count = std::clamp<int64_t>(pixels / kPixelsPerThread, 1, std::min<int>(
		kMaxThreads, std::max(1u, std::thread::hardware_concurrency())));
	std::vector<std::thread> threads;
	for (int i = 0; i < count; i++) {
		PixelRect part = area;
		part.y = area.y + area.height * i / count;
		part.height = area.y + area.height * (i + 1) / count - part.y;
		if (i + 1 == count)
			_Rows(source, sourceStride, target, targetStride, part);
		else {
			threads.emplace_back([=, this] {
				_Rows(source, sourceStride, target, targetStride, part);
			});
		}
	}
	for (std::thread& thread : threads)
		thread.join();
}


void
Scaler::_Rows(const uint32_t* source, size_t sourceStride, uint32_t* target,
	size_t targetStride, const PixelRect& area) const
{
	int left = fX.first[area.x];
	int lastX = area.x + area.width - 1;
	int right = fX.first[lastX] + fX.offset[lastX + 1] - fX.offset[lastX];
	int bytes = (right - left) * 4;
	std::vector<uint32_t> sums(bytes);

	for (int y = area.y; y < area.y + area.height; y++) {
		// Down the columns first: one row of sums, which the compiler vectorizes.
		std::fill(sums.begin(), sums.end(), 0);
		uint32_t* sum = sums.data();
		for (int t = fY.offset[y]; t < fY.offset[y + 1]; t++) {
			uint32_t weight = fY.weights[t];
			const uint8_t* row = (const uint8_t*)source
				+ (fY.first[y] + t - fY.offset[y]) * sourceStride + left * 4;
			for (int i = 0; i < bytes; i++)
				sum[i] += row[i] * weight;
		}
		// Room for the second weight: 8 + 14 bits become 8 + 8.
		for (int i = 0; i < bytes; i++)
			sum[i] = (sum[i] + 32) >> 6;

		uint8_t* out = (uint8_t*)target + y * targetStride + area.x * 4;
		for (int x = area.x; x <= lastX; x++, out += 4) {
			const uint32_t* in = sum + (fX.first[x] - left) * 4;
			uint32_t b = 1 << 21, g = b, r = b, a = b;
			for (int t = fX.offset[x]; t < fX.offset[x + 1]; t++, in += 4) {
				uint32_t weight = fX.weights[t];
				b += in[0] * weight;
				g += in[1] * weight;
				r += in[2] * weight;
				a += in[3] * weight;
			}
			out[0] = b >> 22;
			out[1] = g >> 22;
			out[2] = r >> 22;
			out[3] = a >> 22;
		}
	}
}


void
FitSize(int sourceWidth, int sourceHeight, int availableWidth,
	int availableHeight, int& width, int& height)
{
	availableWidth = std::max(1, availableWidth);
	availableHeight = std::max(1, availableHeight);
	if ((int64_t)sourceWidth * availableHeight
			> (int64_t)sourceHeight * availableWidth) {
		width = availableWidth;
		height = std::max<int64_t>(1, ((int64_t)sourceHeight * availableWidth
			+ sourceWidth / 2) / sourceWidth);
	} else {
		height = availableHeight;
		width = std::max<int64_t>(1, ((int64_t)sourceWidth * availableHeight
			+ sourceHeight / 2) / sourceHeight);
	}
}
