#pragma once

#include <cstdint>

namespace rdr2max::fullscreen
{
    struct Mode
    {
        bool hdr = false;
        bool exclusive = false;
        bool fills_monitor = false;
    };
    enum class Action { None, Restore, Confirmed, Unconfirmed };

    // The worker samples every 250 ms. A normal focus change alone is never a
    // reason to toggle fullscreen: compare the game output on each side of it.
    class Recovery
    {
        enum class Phase { Initial, Focused, Away, Returning, Verifying };
        Phase phase = Phase::Initial;
        Mode baseline;
        uint64_t since = 0;

    public:
        Action sample(bool focused, Mode current, bool keys_busy, uint64_t now)
        {
            if (!focused)
            {
                if (phase != Phase::Initial)
                    phase = Phase::Away;
                return Action::None;
            }
            const bool lost = (baseline.hdr && !current.hdr) ||
                (baseline.exclusive && !current.exclusive) ||
                (baseline.fills_monitor && !current.fills_monitor);
            if (phase == Phase::Away)
            {
                phase = Phase::Returning;
                since = now;
            }
            if (phase == Phase::Returning)
            {
                if (now - since < 900)
                    return Action::None; // Give RDR2 the first opportunity to recover.
                if (lost && now - since < 4500)
                {
                    if (keys_busy)
                        return Action::None;
                    phase = Phase::Verifying;
                    since = now;
                    return Action::Restore;
                }
            }
            Action result = Action::None;
            if (phase == Phase::Verifying)
            {
                if (lost && now - since < 5000)
                    return Action::None;
                result = lost ? Action::Unconfirmed : Action::Confirmed;
            }
            baseline = current;
            phase = Phase::Focused;
            return result;
        }
    };
}
