#pragma once

#include <algorithm>

namespace dishsoap
{
    // Stored as a small integer on LauncherSlot nodes. Keep the numeric values
    // stable: project files use them directly and older files simply omit the
    // property, which means "none".
    enum class LauncherFollowAction
    {
        none = 0,
        next,
        previous,
        random,
        stop,
        target
    };

    inline LauncherFollowAction sanitiseLauncherFollowAction (int value) noexcept
    {
        return static_cast<LauncherFollowAction> (
            std::clamp (value, (int) LauncherFollowAction::none,
                        (int) LauncherFollowAction::target));
    }
}
