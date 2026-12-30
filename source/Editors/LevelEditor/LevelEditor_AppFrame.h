#pragma once

namespace level_editor
{
    template<typename T_FN>
    void app::ForEachLevelSession(T_FN&& Fn)
    {
        for (auto& E : ResourceEditors.m_List)
            if (E && E->m_bOpen)
                if (auto* pSession = dynamic_cast<xlevel::session*>(E.get())) Fn(*pSession);
    }

    // Opens a Level (or a Prefab: a Prefab Editor is the same editor with a prefab as its document) in its own editor (or brings the one it already has to the front) and builds the OpenLevel / OpenPrefab command's reply.
    inline std::string app::OpenLevelEditor(xresource::full_guid LevelGuid)
    {
        const std::uint64_t Value = LevelGuid.m_Instance.m_Value;
        const bool          bPrefab = LevelGuid.m_Type == xecs::prefab::type_guid_v;
        const bool          bScene  = LevelGuid.m_Type == xecs::scene::type_guid_v;
        const char* const   pCommand = bPrefab ? "OpenPrefab" : bScene ? "OpenScene" : "OpenLevel";
        // One writer per Scene: a Scene that a Level (or another Scene editor) has open is not opened a second time - that editor is brought to the front, selecting nothing.
        if (bScene && !ResourceEditors.Find(LevelGuid))
            if (auto* pHolder = xlevel::EditorHoldingScene(xecs::scene::guid{ .m_Instance = LevelGuid.m_Instance }))
            {
                std::string HolderName = "another editor";
                ForEachLevelSession([&](xlevel::session& S) { if (&S.m_CmdContext == pHolder) { HolderName = S.DisplayName(); S.Focus(); } });
                return std::format("OpenScene: {:016X} is already open in {}", Value, HolderName);
            }
        if (bScene) xlevel::GiveSceneAGameIfNone(Value);            // a Scene names no Game: it works under the Level's (or the project's only one), in memory
        if (bPrefab) xlevel::GivePrefabAGameIfNone(Value);          // a prefab that names no Game works under the Level's (or the project's only one), in memory, before its Game is looked at (the first build waits for it)
        if (auto* pOpen = ResourceEditors.Find(LevelGuid); pOpen)
        {
            pOpen->Focus();
            return std::format("{}: {:016X} is already open", pCommand, Value);
        }

#if defined(XECS_BUILD_SHARED)
        // A Level of a Game that has no DLL yet waits for its first build (a command waits right here; the Level tree's open waits in PumpLevels).
        if (const auto Game = xlevel::GameOfDocument(LevelGuid); xlevel::GameNeedsFirstBuild(Game) || xlevel::FirstBuildRunning(Game))
        {
            xlevel::StartFirstBuild(Game);
            xlevel::WaitFirstBuild(Game);
        }
#endif
        auto* pEditor  = ResourceEditors.Open(LevelGuid, xeditor::open_resource_editors::FindLibraryOf(LevelGuid));
        auto* pSession = dynamic_cast<xlevel::session*>(pEditor);
        if (pSession == nullptr || !pSession->m_State.HasDocument())
        {
            if (pEditor) pEditor->m_bOpen = false;          // it never got a Level: drop it
            if (bPrefab || bScene) xlevel::ErasePrefabGameOverride(Value);
            if (bScene) return std::format("OpenScene: failed to open {:016X} ({})", Value, pSession && !pSession->m_OpenError.empty() ? pSession->m_OpenError : std::string("unknown Scene guid or load error"));
            if (bPrefab) return std::format("OpenPrefab: failed to open {:016X} ({})", Value, pSession && !pSession->m_OpenError.empty() ? pSession->m_OpenError : std::string("unknown Prefab guid or load error"));
            return std::format("OpenLevel: failed to open {:016X} (unknown Level guid or load error)", Value);
        }

        // Listed right away, so the very next command can already be addressed to it (Name\Command).
        ResourceEditors.SyncToHost(EditorHost);
        pEditor->Focus();       // its tab in front (console parity: what a person sees after opening it, and what CaptureWindow shows)

        // Component-registry compatibility plan, Phase 4: informational, not blocking - EnsureLoaded already soft-fails a
        // per-entity missing-component-type case on its own; this surfaces it at the command's reply too.
        std::vector<xecs::scene::component_dependency> Missing;
        for (auto& SceneGuid : pSession->m_State.m_OpenScenes)
            for (auto& Dep : xecs::scene::LoadSceneComponentDependencies(xresource_editor::g_LibMgr.m_ProjectPath, SceneGuid))
                if (!xscene::IsComponentInLiveRegistry(*pSession->m_pGameMgr, Dep.m_Guid) && std::find_if(Missing.begin(), Missing.end(), [&](auto& M) noexcept { return M.m_Guid == Dep.m_Guid; }) == Missing.end())
                    Missing.push_back(Dep);

        std::string Result = bScene  ? std::format("Opened Scene {:016X}", Value)
                           : bPrefab ? std::format("Opened Prefab {:016X}, {} scene(s) now open", Value, pSession->m_State.m_OpenScenes.size())
                                     : std::format("Opened Level {:016X}, {} scene(s) now open", Value, pSession->m_State.m_OpenScenes.size());
        if (!Missing.empty())
        {
            // Each one with the script module its scene was saved with, when it says (the module the Game has to list for the component to be there)
            const auto ModuleNames = xlevel::commands::BuildAssetNameMap(xscript::module::type_guid_v);
            std::string Names;
            for (auto& Dep : Missing)
            {
                std::string Item = Dep.m_Name;
                if (Dep.m_Module != 0 && Dep.m_Module != xecs::scene::unknown_module_v)
                {
                    const auto Found = ModuleNames.find(Dep.m_Module);
                    Item += std::format(" (module {})", Found == ModuleNames.end() ? std::format("{:X}", Dep.m_Module) : Found->second);
                }
                Names += (Names.empty() ? "" : ", ") + Item;
            }
            Result += std::format(" - WARNING: {} component type(s) used by these scenes are not currently registered: {}", Missing.size(), Names);
        }
        // The same question, answered from the files: does the Game this Level runs under list the modules its scenes need?
        {
            const std::wstring Project = xlevel::ProjectRoot().wstring();
            xlevel::scene_module_needs Needs;
            for (auto& SceneGuid : pSession->m_State.m_OpenScenes) xlevel::AddSceneModuleNeeds(Needs, Project, SceneGuid.m_Instance.m_Value, /*bTransitive*/ false);
            const auto Named = xlevel::GameOfDocument(LevelGuid);                // no Game: no module's scripts, components or systems
            const auto Game  = Named ? xlevel::ReadGame(Named) : xlevel::project_game{};
            if (!Named || Game.HasGame())
                if (const auto Gaps = xlevel::MissingModules(Needs, Game.m_Modules); !Gaps.empty())
                    Result += std::format(" - ERROR: {} {} module(s) these scenes need (CheckGameCompatibility -Level {:016X} says which)", Named ? "the Game does not list" : "the Level names no Game, so nothing provides", Gaps.size(), Value);
        }
        return Result;
    }

    // Once a frame, at a clean point (before anything draws): open the Levels that were asked for, drop the editors that
    // closed, pump the rest (recompile-check completion, deferred Stop, ...), and aim the workspace commands at the Level the
    // user is working on.
    inline void app::PumpLevels()
    {
        // A Level of a Game whose first Game.dll is still building waits for it.
#if defined(XECS_BUILD_SHARED)
        xlevel::PumpFirstBuilds();
#endif
        {
            auto Pending = std::move(xlevel::g_PendingOpenLevels);
            xlevel::g_PendingOpenLevels.clear();
            for (auto& LevelGuid : Pending)
            {
                if (LevelGuid.m_Type == xecs::prefab::type_guid_v) xlevel::GivePrefabAGameIfNone(LevelGuid.m_Instance.m_Value);
                if (LevelGuid.m_Type == xecs::scene::type_guid_v && !xlevel::EditorHoldingScene(xecs::scene::guid{ .m_Instance = LevelGuid.m_Instance })) xlevel::GiveSceneAGameIfNone(LevelGuid.m_Instance.m_Value);
#if defined(XECS_BUILD_SHARED)
                if (const auto Game = xlevel::GameOfDocument(LevelGuid); xlevel::GameNeedsFirstBuild(Game) || xlevel::FirstBuildRunning(Game))
                {
                    xlevel::StartFirstBuild(Game);
                    xlevel::g_PendingOpenLevels.push_back(LevelGuid);
                    continue;
                }
#endif
                OpenLevelEditor(LevelGuid);
            }
        }

        // What a panel asked an editor to do that opens another editor (Edit in Context), now that nothing is drawing.
        {
            auto Commands = std::move(xlevel::g_PendingLevelCommands);
            xlevel::g_PendingLevelCommands.clear();
            for (auto& Pending : Commands)
                if (std::find(xlevel::g_LevelContexts.begin(), xlevel::g_LevelContexts.end(), Pending.m_pEditor) != xlevel::g_LevelContexts.end())
                {
                    // A query (EditInContext is one): xeditor::Run would look it up among the edit commands and not find it, and RunQuery takes any "X: ..." reply for a failure.
                    xeditor::LogConsole(Pending.m_Command, xeditor::log_source::User);
                    auto Reply = Pending.m_pEditor->m_Undo.Query(Pending.m_Command);
                    if (Reply.find(": ok") == std::string::npos) xeditor::NotifyToast(Reply);
                    xeditor::LogConsole(std::move(Reply), xeditor::log_source::System);
                }
        }

        // A note from the renderer for the person (xlionrender::UserNotice: a second Fog or Smoke in the level, a fifth fog box)
        {
            static std::uint32_t s_SeenNotice = 0;
            const char* pNotice = nullptr;      // (from the renderer's DLL: xlionrender_env.h's own copy here would never change)
            if (const auto Seq = xlionrender::LatestNotice(&pNotice); Seq != s_SeenNotice) { s_SeenNotice = Seq; xeditor::NotifyToast(pNotice); }
        }

        ResourceEditors.DropClosed();

        if (IdleLevel) IdleLevel->PumpBeforeFrame();
        ForEachLevelSession([](xlevel::session& S) { S.PumpBeforeFrame(); });

        xlevel::level_context* pTarget = xlevel::g_pActiveLevelContext;
        if (pTarget == nullptr && IdleLevel) pTarget = &IdleLevel->m_CmdContext;
        if (pTarget != LastLevelTarget && Commands)
        {
            Commands->SetLevelTarget(pTarget);
            LastLevelTarget = pTarget;
        }
    }

    // Measurement (XLION_FRAME_TIMES): the frame's parts, their mean over 120 frames printed; the same parts are the profiler's zones
    // (xprofile: Start begins the first, each Lap ends one and begins the next, whether XLION_FRAME_TIMES is on or not)
    struct frame_times
    {
        static constexpr int n_v = 10;
        const char* m_Names[n_v] = { "levels", "console", "begin", "services", "browser", "resource editors", "level/idle", "overlays", "imgui render", "flip" };
        double      m_Sum[n_v] = {};
        int         m_Frames = 0;
        std::chrono::steady_clock::time_point m_T;
        bool        m_bOn = std::getenv("XLION_FRAME_TIMES") != nullptr;
        xprofile::sequence m_Zones;
        const xprofile::location* const m_pWhere[n_v] = { XPROFILE_LOCATION("Frame: levels"), XPROFILE_LOCATION("Frame: console"), XPROFILE_LOCATION("Frame: begin"), XPROFILE_LOCATION("Frame: services")
            , XPROFILE_LOCATION("Frame: browser"), XPROFILE_LOCATION("Frame: resource editors"), XPROFILE_LOCATION("Frame: level/idle"), XPROFILE_LOCATION("Frame: overlays")
            , XPROFILE_LOCATION("Frame: imgui render"), XPROFILE_LOCATION("Frame: flip") };
        void Start() noexcept { if (m_bOn) m_T = std::chrono::steady_clock::now(); m_Zones.Next(m_pWhere[0]); }
        void Lap(int i) noexcept
        {
            if (i + 1 < n_v) m_Zones.Next(m_pWhere[i + 1]); else m_Zones.End();
            if (!m_bOn) return;
            const auto N = std::chrono::steady_clock::now(); m_Sum[i] += std::chrono::duration<double, std::milli>(N - m_T).count(); m_T = N;
        }
        void End() noexcept
        {
            if (++m_Frames < 120) return;
            std::string L = "FRAMETIMES";
            double All = 0;
            for (int i = 0; i < n_v; ++i) { L += std::format(" {} {:.2f}", m_Names[i], m_Sum[i] / m_Frames); All += m_Sum[i]; m_Sum[i] = 0; }
            std::printf("%s; all %.2f ms\n", L.c_str(), All / m_Frames); std::fflush(stdout);
            m_Frames = 0;
        }
    };
    inline frame_times g_FrameTimes;

    // The window's close button (xgpu::close_request): nothing unsaved, it closes; else the question - Save All (closes when everything saved),
    // Don't Save, Cancel - over the editor, the same question closing one editor asks. What counts is what the Unsaved command lists.
    inline void app::DrawQuitQuestion()
    {
        auto Unsaved = [this]
        {
            std::vector<std::string> Names;
            for (auto& E : ResourceEditors.m_List)
                if (E && E->m_bOpen && E->isLoaded() && E->HasPendingChanges()) Names.push_back(E->DisplayName());
            if (xresource_editor::g_LibMgr.isReadyToSave()) Names.push_back("Resource database");
            return Names;
        };
        if (xgpu::close_request::s_bRequested.exchange(false))
        {
            if (Unsaved().empty()) ExitState.bRequested = true;
            else                   bAskQuit = true;
        }
        constexpr const char* pTitle = "Unsaved changes###QuitQuestion";
        if (bAskQuit) { ImGui::OpenPopup(pTitle); bAskQuit = false; }
        if (!ImGui::BeginPopupModal(pTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        const auto Names = Unsaved();
        ImGui::TextUnformatted("Close xLION? These have changes that are not saved:");
        for (const auto& N : Names) ImGui::BulletText("%s", N.c_str());
        if (ImGui::Button("Save All"))
        {
            const auto Report = EditorHost.m_SaveAll.Run();
            if (Report.m_Failed.empty() && Unsaved().empty()) ExitState.bRequested = true;
            else
            {
                std::string Why; for (const auto& F : Report.m_Failed) Why += F + "; ";
                xeditor::NotifyModal(std::format("Not closed: some changes could not be saved: {}", Why));
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't Save")) { ExitState.bRequested = true; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    inline void app::Frame()
    {
        XPROFILE_SCOPE("Editor frame");
        ++FrameNumber;
        auto& FT = g_FrameTimes;
        FT.Start();
        xeditor::diagnostics::Log("frame %llu begin", static_cast<unsigned long long>(FrameNumber));

        // The resources compiled again since the last frame: their references move to the new data as they are asked for this frame
        ResourceUpdates.Apply();

        // No manual "Reload Game" button - recompiling is something the editor just does for you. Two automatic
        // triggers only: the window regaining OS focus, and the Play button itself (see xlevel::RequestPlay).
#if defined(XECS_BUILD_SHARED)
        if (xgpu::tools::imgui::ConsumeWindowFocusGained())
            EditorHost.on_focus_regain();
#else
        xgpu::tools::imgui::ConsumeWindowFocusGained(); // still consume the edge - just nothing to react to without a Game.dll
#endif

        // Checked unconditionally, every frame, BEFORE BeginRendering starts this frame - see
        // xlevel::session::PumpBeforeFrame's own comment for why this can never move into Render().
        PumpLevels();
        // What the running game's characters play, for the package editor's clip map, while one shows it (each Level's game runs in its own copy of the engine)
        if (xanimation::g_LiveClips.Wanted()) ForEachLevelSession([](xlevel::session& S)
        {
            xanimation::live_clip C[64]; const int n = S.m_pRender && S.m_pGameMgr ? S.m_pRender->LiveClips(S.m_pGameMgr.get(), C, 64) : 0;
            for (int i = 0; i < n; ++i) xanimation::g_LiveClips.Tell(C[i]);
        });
        FT.Lap(0);

        // The command pipe waits for the first Game.dll build too: a script sees the editor as ready only once its Levels can open.
        const auto ConsoleLogCountBefore = EditorHost.m_ConsoleLog.size();
        if (!xlevel::Services().InitialBuild())
            level_editor::PumpCommandConsolePipe(ConsolePipeBridge, LevelEditorHistory, EditorHost.m_ConsoleLog);
        if (EditorHost.m_ConsoleLog.size() != ConsoleLogCountBefore)
            EditorHost.m_IdleWork.NotifyActivity();

        FT.Lap(1);
        if (xgpu::tools::imgui::BeginRendering(true))
        {
            xeditor::diagnostics::Log("frame %llu BeginRendering skipped", static_cast<unsigned long long>(FrameNumber));
            FT.m_Zones.End();                               // (its zone ends inside the frame's)
            return;
        }
        xeditor::diagnostics::Log("frame %llu BeginRendering complete", static_cast<unsigned long long>(FrameNumber));
#if defined(_WIN32)
        {   // files dragged in from Explorer, over any window of the editor (Viewports[0]'s handle is the breach itself, not a window)
            std::vector<HWND> Windows{ reinterpret_cast<HWND>(MainWindow.getSystemWindowHandle()) }; const auto& Viewports = ImGui::GetPlatformIO().Viewports;
            for (int i = 1; i < Viewports.Size; ++i) if (Viewports[i]->PlatformHandle) Windows.push_back(reinterpret_cast<HWND>(static_cast<xgpu::window*>(Viewports[i]->PlatformHandle)->getSystemWindowHandle()));
            xresource_editor::external_files::Listen(Windows);
        }
#endif
        xresource_editor::external_files::Frame();
        FT.Lap(2);

#if defined(_WIN32) || defined(XLION_LINUX_GUI)
        // The title bar first: it takes the top of the main viewport, the dock space starts below it
        {
            // The compile queue for the title bar's progress (as CompileStatus counts it: compiling + waiting, failed)
            auto&       Compilation = xresource_editor::g_LibMgr.m_Compilation;
            std::size_t Remaining = 0, Failed = 0;
            { std::lock_guard Lk(Compilation.m_Compiling.m_Mutex); Remaining += Compilation.m_Compiling.m_List.size(); }
            { xcontainer::lock::scope Lk(Compilation.m_Queue); for (auto& Q : Compilation.m_Queue.get()) Remaining += Q.size(); }
            { std::scoped_lock Lk(Compilation.m_Failed.m_Mutex); Failed = Compilation.m_Failed.m_Map.size(); }
            // Warnings: the resources whose newest compile in the history (capped, ~200) ended with warnings; read a few times a second
            static std::size_t  Warnings = 0;
            static double       WarnTime = -1.0;
            if (ImGui::GetTime() - WarnTime > 0.5)
            {
                WarnTime = ImGui::GetTime();
                std::unordered_map<xresource::full_guid, bool> Last;
                {
                    std::lock_guard Lk(Compilation.m_Historical.m_Mutex);
                    for (auto& H : Compilation.m_Historical.m_List)
                        if (H.m_Log) { xcontainer::lock::scope L(*H.m_Log);
                                       Last[H.m_Entry.m_FullGuid] = H.m_Log->get().m_Result == xresource_editor::compilation::historical_entry::result::SUCCESS_WARNINGS; }
                }
                Warnings = 0;
                for (auto& [G, bWarn] : Last) Warnings += bWarn;
            }
            title_bar::Draw(MainWindow, xresource_editor::g_LibMgr.m_ProjectPath, BrandIcon.get(), Remaining, Failed, Warnings);
        }
#endif

        // Real mouse/keyboard activity this frame resets Idle Work's clock AND cancels any in-flight idle task.
        if (xeditor::DetectUserInputActivity())
        {
            EditorHost.m_IdleWork.NotifyActivity();
            xeditor::RequestIdleWorkCancel();
        }
        EditorHost.pump_services();
        EditorHost.m_GIAllowance.NewFrame();
        FT.Lap(3);

        // Keys pressed this frame go to the actions that were live in the last one; this frame's panels register theirs as they draw.
        Actions.NewFrame();
        Actions.Global(HostActions, "Drawer", "Palette", "Keyboard", "Explain", "Logs");

        // Asset open drain (drawer works even with the Level peer tab closed): a newly created or just-selected
        // Level/Scene asset routes into the Level session the same way a double-click does through
        // WireAssetBrowser's m_OnOpenAsset - see that file's own comment.
        {
            AssetBrowser.SetDevice(Device);
            AssetBrowser.EnsureInitialized(xresource_editor::g_LibMgr, xresource::g_Mgr);

            xresource_editor::g_AssetBrowserPopup.SetDevice(Device);
            xresource_editor::g_AssetBrowserPopup.RenderAsPopup(xresource_editor::g_LibMgr, xresource::g_Mgr);

            auto RouteAsset = [this](xresource::full_guid Guid) noexcept
            {
                if (Guid.m_Type == xecs::level::type_guid_v)
                {
                    xlevel::QueueOpenLevel(Guid);       // opened at the start of the next frame (PumpLevels)
                }
                else if (Guid.m_Type == xecs::scene::type_guid_v)
                {
                    // A Scene opens in an editor of its own (it is added to a Level by dropping it on the Level, or AddScene).
                    xlevel::QueueOpenLevel(Guid);
                }
            };

            if (auto NewAsset = AssetBrowser.getNewAsset(); NewAsset.empty() == false)
                RouteAsset(NewAsset);
            else if (auto SelAsset = AssetBrowser.getSelectedAsset(); SelAsset.empty() == false)
                RouteAsset(SelAsset);
        }

        // Every open resource editor (Level's own singleton session included) renders itself - see
        // xlevel_session.h's own Render() for what used to be hand-rendered here directly.
        FT.Lap(4);
        ResourceEditors.RenderAll();
        FT.Lap(5);

        // The error popup belongs to the application, not to one editor: it is drawn here, once a frame, whichever editor is in front (drawn from
        // the Level editor it never showed while another editor had the screen), and it opens in the middle of the editor that had the focus.
        EditorHost.render_notifications();
        DrawQuitQuestion();

        // With no Level open there is still a (empty) Level tab, like at startup: its File menu reaches the Asset Browser to open one.
        {
            bool bAnyLevel = false;
            ForEachLevelSession([&](xlevel::session&) { bAnyLevel = true; });
            if (!bAnyLevel && IdleLevel) IdleLevel->Render();
        }
        // Host Drawer last so it stacks above Level and resource editor peer windows (same OS window).
        FT.Lap(6);
        EditorHost.draw_host_drawers();
        ximgui::actions::DrawPalette(Actions);         // over everything
        ximgui::actions::DrawKeyboardOverlay(Actions);
        ximgui::actions::DrawPinnedCard(Actions);
        ximgui::actions::DrawStatusLine(Actions);
        level_editor::timeline_lab::Draw();            // the Timeline Lab's window when shown (TimelineLab -Show true)
        xeditor::g_FrameTasks.Run();                   // every open editor's own upkeep, in front or not
        level_editor::finger::Draw();                  // the AI's finger, over everything (Finger command)
        Actions.EndFrame();

        FT.Lap(7);
        xgpu::tools::imgui::Render();
        FT.Lap(8);

#if defined(XLION_LINUX_GUI)
        // Linux: ImGui's mouse cursor on the X windows - the main one and every detached viewport (Win32 takes the
        // window class cursor; X keeps one per window). Viewports[0]'s handle is the breach itself, not a window.
        {
            unsigned long Windows[32];
            int           Count = 0;
            Windows[Count++] = static_cast<unsigned long>(MainWindow.getSystemWindowHandle());
            const auto& Viewports = ImGui::GetPlatformIO().Viewports;
            for (int i = 1; i < Viewports.Size && Count < 32; ++i)
                if (Viewports[i]->PlatformHandle) Windows[Count++] = static_cast<unsigned long>(static_cast<xgpu::window*>(Viewports[i]->PlatformHandle)->getSystemWindowHandle());
            xlion::linux_gui::SetCursor(ImGui::GetMouseCursor(), Windows, Count);
        }
#endif

        g_WindowCapture.BeforeFlip(MainWindow);
        g_WindowNoise.BeforeFlip(MainWindow);
        MainWindow.PageFlip();
        {   // XLION_MAX_FPS=<n>: the frames held to at most n a second (frame-rate sensitivity of the game's feel: 30 / 60 / 120 - the human-feel
            // sensors, 2026-12-20); unset: as fast as the device presents
            static const double s_MinDt = [] { const char* e = std::getenv("XLION_MAX_FPS"); const double f = e ? std::atof(e) : 0.0; return f > 0 ? 1.0 / f : 0.0; }();
            // XLION_FIXED_STEP=1: no sleeping - the test clock moves one frame's dt (the same 1/n and hitch pattern) and the game reads it
            if (xlioncore::test_clock::Tick() > 0) {}
            else if (s_MinDt > 0)
            {
                // XLION_UNEVEN_FRAMES=1: a fixed, reproducible hitch pattern on top of the cap - every 10th frame 30 ms, every 7th 4 ms (a busy
                // machine's frame times; the frame-rate invariance gate's "uneven" condition, 2026-12-21)
                static const bool s_bUneven = [] { const char* e = std::getenv("XLION_UNEVEN_FRAMES"); return e && *e == '1'; }();
                static std::uint64_t s_N = 0; ++s_N;
                const double Dt = !s_bUneven ? s_MinDt : (s_N % 10 == 0) ? 0.030 : (s_N % 7 == 0) ? 0.004 : s_MinDt;
                static auto s_Next = std::chrono::steady_clock::now();
                s_Next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(Dt));
                const auto Now = std::chrono::steady_clock::now();
                // (a late frame starts the next period from now - catching up ran bursts of fast frames: "120" measured median 200 fps; and the
                // sleep stops 2 ms short and spins the rest - Windows' sleep oversleeps by up to a timer tick. 2026-12-21)
                if (s_Next > Now)
                {
                    if (s_Next - Now > std::chrono::milliseconds(2)) std::this_thread::sleep_until(s_Next - std::chrono::milliseconds(2));
                    while (std::chrono::steady_clock::now() < s_Next) std::this_thread::yield();
                }
                else s_Next = Now;
            }
        }
        // The pipeline cache saved every 30 s when it grew (the device writes nothing otherwise), not only at shutdown: an editor that is
        // killed or crashes kept none of its pipelines - the next Police open spent ~70 s making them again in Debug (1 s with a saved cache)
        if (!PipelineCachePath.empty())
        {
            static auto s_Last = std::chrono::steady_clock::now();
            if (const auto Now = std::chrono::steady_clock::now(); Now - s_Last > std::chrono::seconds(30)) { s_Last = Now; (void)Device.SavePipelineCache(PipelineCachePath); }
        }
        g_WindowCapture.AfterFlip();
        g_WindowNoise.AfterFlip();
        XPROFILE_FRAME();
    #if defined(XLION_PROFILE) && XLION_PROFILE
        xprofile::MemCounter("Editor executable: new/delete", g_HeapBytes.load(std::memory_order_relaxed), g_HeapBlocks.load(std::memory_order_relaxed));
    #endif

        xresource::g_Mgr.OnEndFrameDelegate();
        xtexture_residency::Update(xresource::g_Mgr);        // the textures' residency transitions that are due (TextureResidency)
        FT.Lap(9);
        if (FT.m_bOn) FT.End();

        xeditor::diagnostics::Log("frame %llu end", static_cast<unsigned long long>(FrameNumber));
    }
}
