// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QRect>

#include <algorithm>
#include <optional>
#include <vector>

namespace chatterino::jiltv {

/// Shelf packing: low allocation cost for chat's many small equal-height
/// images. Pages are immutable until whole-page eviction, so coordinates never
/// move under recorded draws. Fragmented pages can be reclaimed when inactive.
class AtlasPacking
{
public:
    explicit AtlasPacking(int side = 1024)
        : side_(side)
    {
    }

    std::optional<QRect> insert(QSize size)
    {
        if (size.isEmpty() || size.width() > side_ || size.height() > side_)
        {
            return std::nullopt;
        }
        for (auto &shelf : shelves_)
        {
            if (size.height() <= shelf.height &&
                size.width() <= side_ - shelf.x)
            {
                const QRect rect(QPoint(shelf.x, shelf.y), size);
                shelf.x += size.width();
                used_ += size.width() * size.height();
                return rect;
            }
        }
        if (size.height() > side_ - bottom_)
        {
            return std::nullopt;
        }
        const QRect rect(QPoint(0, bottom_), size);
        shelves_.push_back({size.width(), bottom_, size.height()});
        bottom_ += size.height();
        used_ += size.width() * size.height();
        return rect;
    }

    // keeps every placement; shelves may extend into the new area
    void grow(int side)
    {
        side_ = std::max(side_, side);
    }

    int side() const
    {
        return side_;
    }

    int usedArea() const
    {
        return used_;
    }
    int reservedArea() const
    {
        return bottom_ * side_;
    }

private:
    struct Shelf {
        int x;
        int y;
        int height;
    };
    int side_;
    int bottom_ = 0;
    int used_ = 0;
    std::vector<Shelf> shelves_;
};

}  // namespace chatterino::jiltv
