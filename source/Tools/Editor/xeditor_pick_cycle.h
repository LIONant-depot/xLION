#ifndef XEDITOR_PICK_CYCLE_H
#define XEDITOR_PICK_CYCLE_H
#pragma once
// Click again to pick what is behind (Tomas 2026-11-30: "if the user does not move the mouse the item selected won't render their ID again... so
// that if the user clicks again anything hidden by the first item then be selected"; Unity and Blender do the same: clicking repeatedly on one
// spot cycles through what overlaps there). Every viewport that picks gives its hits nearest first; while the mouse has not moved since the last
// click, the next click picks the hit after the one picked last (wrapping), and the hover shows that one. A move starts again at the nearest.
#include "imgui.h"
#include <algorithm>
#include <span>

namespace xeditor
{
    struct pick_cycle
    {
        ImVec2  m_At{ -1e9f, -1e9f };     // where the last click picked
        int     m_Last = -1;               // what it picked
        float   m_Slop = 3.0f;             // pixels the mouse may drift and still count as "not moved"

        bool Still(const ImVec2& Mouse) const noexcept { return std::abs(Mouse.x - m_At.x) <= m_Slop && std::abs(Mouse.y - m_At.y) <= m_Slop; }

        // What a click here would pick: Hits nearest first (ids, no repeats); -1 when nothing is under the mouse
        int Next(std::span<const int> Hits, const ImVec2& Mouse) const noexcept
        {
            if (Hits.empty()) return -1;
            if (!Still(Mouse) || m_Last < 0) return Hits[0];
            const auto It = std::find(Hits.begin(), Hits.end(), m_Last);
            return It == Hits.end() || std::next(It) == Hits.end() ? Hits[0] : *std::next(It);
        }

        // Call on the click: returns what to select and remembers it
        int Click(std::span<const int> Hits, const ImVec2& Mouse) noexcept
        {
            const int Id = Next(Hits, Mouse);
            m_At = Mouse; m_Last = Id;
            return Id;
        }
    };
}

#ifdef XEDITOR_PICK_CYCLE_TEST
#include <cassert>
inline void xeditor_pick_cycle_test() noexcept
{
    xeditor::pick_cycle C; const int H[] = { 7, 3, 9 }; const ImVec2 P{ 10, 10 };
    assert(C.Click(H, P) == 7); assert(C.Click(H, P) == 3); assert(C.Click(H, P) == 9); assert(C.Click(H, P) == 7);     // cycles and wraps
    assert(C.Next(H, ImVec2{ 30, 10 }) == 7);                                                                              // moved: the nearest
    assert(C.Click(std::span<const int>{}, P) == -1);
}
#endif
#endif
