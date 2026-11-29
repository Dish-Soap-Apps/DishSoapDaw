#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace dishsoap::vocal_pitch_component_layout
{
    struct Rectangle
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;

        bool empty() const noexcept { return width <= 0 || height <= 0; }
        int right() const noexcept { return x + width; }
        int bottom() const noexcept { return y + height; }
    };

    struct Layout
    {
        Rectangle status;
        Rectangle canvas;
        Rectangle navigation;
        Rectangle inspector;
        std::vector<Rectangle> buttons;
        bool invalid = false;
        std::string error;

        bool ok() const noexcept { return ! invalid; }
    };

    inline Layout makeLayout (int width, int height, std::size_t buttonCount,
                              bool showTools = false)
    {
        constexpr int padding = 12;
        constexpr int statusHeight = 28;
        constexpr int statusGap = 6;
        constexpr int canvasGap = 8;
        constexpr int buttonHeight = 36;   // every control is a full-size press target
        constexpr int buttonGap = 5;
        constexpr int minimumButtonWidth = 96;
        constexpr int minimumCanvasHeight = 96;
        // Raised from 8 when the editor gained its playback transport. The
        // cap is a sanity bound, not a design limit: exceeding it makes
        // makeLayout INVALID, which collapses every child to zero size rather
        // than degrading. Adding a control past this without raising it takes
        // the whole editor out - which is how the visual regression below
        // caught the transport's first three-button version.
        constexpr std::size_t maximumButtonCount = 10;

        Layout result;
        if (width <= padding * 2 || height <= padding * 2
            || buttonCount == 0 || buttonCount > maximumButtonCount)
        {
            result.invalid = true;
            result.error = "Invalid vocal editor component layout request.";
            return result;
        }

        const int usableWidth = width - padding * 2;
        const int maximumColumns = std::max (1, std::min (
            (int) buttonCount,
            (usableWidth + buttonGap)
                / (minimumButtonWidth + buttonGap)));
        const int rows = ((int) buttonCount + maximumColumns - 1)
            / maximumColumns;
        // Rebalance wrapped controls so an eight-item minimum-width layout is
        // two even rows rather than seven controls followed by one.
        const int columns = ((int) buttonCount + rows - 1) / rows;
        const int controlsHeight = rows * buttonHeight
            + (rows - 1) * buttonGap;
        const int canvasTop = padding + statusHeight + statusGap;
        const int controlsTop = height - padding - controlsHeight;
        const int canvasHeight = controlsTop - canvasGap - canvasTop;
        if (usableWidth < minimumButtonWidth
            || canvasHeight < minimumCanvasHeight)
        {
            result.invalid = true;
            result.error = "Vocal editor component is below its usable size.";
            return result;
        }

        result.status = { padding, padding, usableWidth, statusHeight };
        result.canvas = {
            padding, canvasTop, usableWidth, canvasHeight
        };
        if (showTools)
        {
            constexpr int navigationHeight = 36 + 6 + 36;   // the scale row over the view row
            constexpr int inspectorWidth = 208;
            constexpr int toolGap = 8;
            if (usableWidth < 600 || canvasHeight < navigationHeight + toolGap + 190)
            {
                result.invalid = true;
                result.error = "Vocal editor tools are below their usable size.";
                return result;
            }
            result.navigation = { padding, canvasTop, usableWidth, navigationHeight };
            result.canvas.y += navigationHeight + toolGap;
            result.canvas.height -= navigationHeight + toolGap;
            result.canvas.width -= inspectorWidth + toolGap;
            result.inspector = { result.canvas.right() + toolGap, result.canvas.y,
                                 inspectorWidth, result.canvas.height };
        }
        result.buttons.reserve (buttonCount);
        for (int row = 0; row < rows; ++row)
        {
            const int first = row * columns;
            const int count = std::min (
                columns, (int) buttonCount - first);
            const int cellWidth = (usableWidth - (count - 1) * buttonGap)
                / count;
            int x = padding;
            for (int column = 0; column < count; ++column)
            {
                const int itemWidth = column == count - 1
                    ? padding + usableWidth - x : cellWidth;
                result.buttons.push_back ({
                    x, controlsTop + row * (buttonHeight + buttonGap),
                    itemWidth, buttonHeight
                });
                x += itemWidth + buttonGap;
            }
        }
        return result;
    }
}
