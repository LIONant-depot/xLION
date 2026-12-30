#ifndef XEDITOR_FRAME_TASKS_H
#define XEDITOR_FRAME_TASKS_H
#pragma once

// Work an editor has to do once a frame whether or not it is the one in front. An editor's panels are drawn only while its tab
// shows, so upkeep that hung on a panel stood still for an editor behind another: a model made by command there never got its
// mesh name (three AIs in one editor, 2026-12-30). The host runs these once a frame, in the middle of the frame, where a
// render pass of one's own may be opened (as a panel may).
//   const int Id = xeditor::g_FrameTasks.Add([this] { ... });      ...      xeditor::g_FrameTasks.Remove(Id);
#include <functional>
#include <utility>
#include <vector>

namespace xeditor
{
    struct frame_tasks
    {
        std::vector<std::pair<int, std::function<void()>>> m_Tasks;
        int                                                m_Next = 1;

        int  Add(std::function<void()> Fn) noexcept { m_Tasks.emplace_back(m_Next, std::move(Fn)); return m_Next++; }
        void Remove(int Id) noexcept { std::erase_if(m_Tasks, [&](auto& T) { return T.first == Id; }); }
        // (a task may add or remove tasks: the ids of this frame are taken first, and one that is gone by its turn is skipped)
        void Run() noexcept
        {
            std::vector<int> Ids; Ids.reserve(m_Tasks.size());
            for (auto& T : m_Tasks) Ids.push_back(T.first);
            for (int Id : Ids)
                for (std::size_t i = 0; i < m_Tasks.size(); ++i)
                    if (m_Tasks[i].first == Id) { auto Fn = m_Tasks[i].second; Fn(); break; }
        }
    };
    inline frame_tasks g_FrameTasks;
}
#endif
