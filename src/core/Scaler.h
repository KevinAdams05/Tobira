/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef SCALER_H
#define SCALER_H

#include <stddef.h>
#include <stdint.h>
#include <vector>

struct PixelRect {
	int	x = 0, y = 0, width = 0, height = 0;

	bool IsEmpty() const { return width <= 0 || height <= 0; }
	PixelRect Union(const PixelRect& other) const;
	PixelRect Clipped(int maxWidth, int maxHeight) const;
};

// Resizes 32-bit pictures. When it shrinks one, every source pixel counts with the area
// it covers, so that text on a 4K desktop stays readable on a smaller screen. When it
// enlarges one, it interpolates. It can redo only the part that changed.
class Scaler {
public:
							Scaler();

			void			SetSizes(int sourceWidth, int sourceHeight,
								int width, int height);
			int				Width() const { return fX.size; }
			int				Height() const { return fY.size; }

			// The part of the result that a part of the source affects.
			PixelRect		Affected(const PixelRect& source) const;

			void			Scale(const uint32_t* source, size_t sourceStride,
								uint32_t* target, size_t targetStride,
								const PixelRect& area) const;
				// Strides are in bytes.

private:
			struct Axis {
				int			sourceSize = 0;
				int			size = 0;
				std::vector<int> first;		// first source pixel, per target pixel
				std::vector<int> offset;	// into weights, one more than size
				std::vector<uint16_t> weights;

				void		Set(int source, int target);
				void		Affected(int start, int length, int& first,
								int& count) const;
			};

			void			_Rows(const uint32_t* source, size_t sourceStride,
								uint32_t* target, size_t targetStride,
								const PixelRect& area) const;

			Axis			fX;
			Axis			fY;
};

// The largest size with the source's proportions that fits into the available one.
void FitSize(int sourceWidth, int sourceHeight, int availableWidth,
	int availableHeight, int& width, int& height);

#endif
