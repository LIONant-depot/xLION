#pragma once

#include <cfloat>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "source/Assets/xlion_icon_resource.h"
#include "source/Tools/xgpu_xcore_bitmap_helpers.h"
#include "dependencies/xbmp_tools/src/xbmp_tools.h"
#include "imgui_internal.h"

//-----------------------------------------------------------------------------------
// The editor's own title bar (Windows; Linux too, see Install below): the OS caption is taken away and this bar is drawn in its place, the color
// of the dock tab strip right below it (the two read as one dark band). Left: "Project: <project>". Center: the
// xLION wordmark. Right of the wordmark: the frame rate and its history. Far right: minimize, maximize, close.
//
// Only the drawing is ImGui; the mouse on the bar is the OS's: the window's WM_NCHITTEST says HTCAPTION over the
// bar (drag, double-click to maximize, Aero Snap, right-click system menu all stay native), HTMIN/MAX/CLOSE over
// the three buttons (Windows 11 shows its snap layouts over Maximize), the resize edges as they were, and
// HTCLIENT where an ImGui window (a popup, a floating panel) lies over the bar. The bar itself takes no input.
//
// The window is xGPU's (xgpu_windows_window.cpp): its procedure is subclassed here, so xGPU itself is unchanged
// and its other windows (the detached viewports) keep their native frames.
//-----------------------------------------------------------------------------------
namespace level_editor::title_bar
{
    struct rect
    {
        float m_X0 = 0, m_Y0 = 0, m_X1 = 0, m_Y1 = 0;
        bool Contains(float X, float Y) const noexcept { return X >= m_X0 && X < m_X1 && Y >= m_Y0 && Y < m_Y1; }
    };

    enum button : int { BUTTON_NONE = -1, BUTTON_MINIMIZE, BUTTON_MAXIMIZE, BUTTON_CLOSE, BUTTON_COUNT };

    // The frame rate, sampled at a fixed pace (so the graph always spans the same time, whatever the rate is)
    struct fps_history
    {
        static constexpr int    count_v    = 96;            // one sample a pixel of the graph
        static constexpr double interval_v = 0.125;         // seconds a sample: the graph shows the last 12 seconds

        using clock = std::chrono::steady_clock;

        float             m_Samples[count_v] = {};
        int               m_Next   = 0;                     // where the next sample goes (the oldest one)
        int               m_Filled = 0;
        int               m_Frames = 0;
        clock::time_point m_Start  = clock::now();

        void Frame() noexcept
        {
            ++m_Frames;
            const auto   Now     = clock::now();
            const double Elapsed = std::chrono::duration<double>(Now - m_Start).count();
            if (Elapsed < interval_v) return;
            // A long stall (a modal OS loop: the window being dragged) is one slow sample, not many
            m_Samples[m_Next] = static_cast<float>(m_Frames / Elapsed);
            m_Next   = (m_Next + 1) % count_v;
            m_Filled = m_Filled < count_v ? m_Filled + 1 : count_v;
            m_Frames = 0;
            m_Start  = Now;
        }

        float Sample(int Age) const noexcept { return m_Samples[(m_Next - 1 - Age + count_v * 2) % count_v]; }   // Age 0 = the latest

        // What the counter shows: the last half second, so it can be read
        float Current() const noexcept
        {
            const int N = m_Filled < 4 ? m_Filled : 4;
            if (N == 0) return 0;
            float Sum = 0;
            for (int i = 0; i < N; ++i) Sum += Sample(i);
            return Sum / N;
        }
    };

    // The compile queue as a batch (Tomas 2026-11-18): how many resources were marked for compiling since the queue was last empty, and how many
    // are left - so anyone glancing at the window sees whether it is busy and how long until it is done
    struct compile_batch
    {
        std::size_t m_Total     = 0;                        // marked since the queue was last empty
        std::size_t m_Remaining = 0;                        // compiling + waiting, now
        std::size_t m_Failed    = 0;
        std::size_t m_Warnings  = 0;                        // resources whose last compile ended with warnings

        void Update(std::size_t Remaining, std::size_t Failed, std::size_t Warnings) noexcept
        {
            m_Warnings = Warnings;
            if (Remaining == 0)                    m_Total = 0;                          // the batch is over
            else if (Remaining > m_Remaining)      m_Total += Remaining - m_Remaining;   // more were marked (the first ones included)
            if (m_Total < Remaining)               m_Total = Remaining;
            m_Remaining = Remaining;
            m_Failed    = Failed;
        }
    };

    struct state
    {
        float             m_Height = 0;                     // of the bar, in client pixels (0: not drawn yet - the OS caption hit-test is not taken over)
        rect              m_Buttons[BUTTON_COUNT];          // client coordinates, as the hit-test wants them
        std::vector<rect> m_Holes;                          // the ImGui windows over the bar: they get the mouse
        int               m_Hot     = BUTTON_NONE;          // the button the mouse is over (set by the window procedure)
        int               m_Pressed = BUTTON_NONE;
        fps_history       m_Fps;
        compile_batch     m_Compile;
        std::wstring      m_ProjectPath;                    // what m_ProjectName was made from
        std::string       m_ProjectName;
        bool              m_bAIInput = false;               // the title says AI-only input (xgpu::virtual_input active)
        bool              m_bEscWas  = false;               // the person's Esc was down last frame
#if defined(_WIN32)
        HWND              m_hWnd     = nullptr;
        WNDPROC           m_PrevProc = nullptr;
        HICON             m_hIcon    = nullptr;
#elif defined(XLION_LINUX_GUI)
        unsigned long     m_XWindow     = 0;                // the main window (X11)
        bool              m_bMaximized  = false;            // asked of the window manager now and then (a round trip)
        int               m_StateFrames = 0;
#endif
    };

    inline state& State() noexcept { static state S; return S; }

    // The project's name as a person calls it: its folder's, without the .lionprj
    inline std::string ProjectName(const std::wstring& ProjectPath) noexcept
    {
        if (ProjectPath.empty()) return "No project";
        std::filesystem::path Path(ProjectPath);
        while (!Path.empty() && !Path.has_filename()) Path = Path.parent_path();      // a trailing separator
        if (Path.extension() == L".lionprj") Path = Path.stem();
        else                                 Path = Path.filename();
        const std::u8string U8 = Path.u8string();
        return std::string(U8.begin(), U8.end());
    }

    inline std::filesystem::path BrandAssetPath(const wchar_t* pName) noexcept
    {
        std::error_code Ec;
#if defined(_WIN32)
        wchar_t ModulePath[MAX_PATH] = {};
        const DWORD Length = GetModuleFileNameW(nullptr, ModulePath, static_cast<DWORD>(std::size(ModulePath)));
        const std::filesystem::path ModuleDir = Length == 0 || Length >= std::size(ModulePath)
            ? std::filesystem::path()
            : std::filesystem::path(ModulePath).parent_path();
#else
        const std::filesystem::path ModuleDir = std::filesystem::read_symlink("/proc/self/exe", Ec).parent_path();
#endif
        if (!ModuleDir.empty() && std::filesystem::exists(ModuleDir / pName, Ec)) return ModuleDir / pName;

        // Development builds place the executable below Build\ while the source asset stays in source\Assets\.
        for (std::filesystem::path Dir = ModuleDir; !Dir.empty(); Dir = Dir.parent_path())
        {
            const auto Candidate = Dir / L"source" / L"Assets" / pName;
            if (std::filesystem::exists(Candidate, Ec)) return Candidate;
            if (Dir == Dir.parent_path()) break;
        }

        const auto WorkingDirectoryCandidate = std::filesystem::current_path(Ec) / L"source" / L"Assets" / pName;
        if (!Ec && std::filesystem::exists(WorkingDirectoryCandidate, Ec)) return WorkingDirectoryCandidate;
        return ModuleDir.empty() ? std::filesystem::path(pName) : ModuleDir / pName;
    }

    inline std::filesystem::path BrandTexturePath() noexcept { return BrandAssetPath(L"xlion_icon.png"); }

#if defined(_WIN32)

    inline int ButtonHitCode(int Button) noexcept
    {
        switch (Button)
        {
        case BUTTON_MINIMIZE: return HTMINBUTTON;
        case BUTTON_MAXIMIZE: return HTMAXBUTTON;
        case BUTTON_CLOSE:    return HTCLOSE;
        default:              return HTNOWHERE;
        }
    }

    inline int ButtonOfHitCode(WPARAM Hit) noexcept
    {
        switch (Hit)
        {
        case HTMINBUTTON: return BUTTON_MINIMIZE;
        case HTMAXBUTTON: return BUTTON_MAXIMIZE;
        case HTCLOSE:     return BUTTON_CLOSE;
        default:          return BUTTON_NONE;
        }
    }

    inline LRESULT CALLBACK WindowProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) noexcept
    {
        auto& S = State();
        switch (Msg)
        {
        case WM_NCCALCSIZE:
            if (wParam == TRUE)
            {
                // The default frame, minus its top: the sides and the bottom keep their native resize borders (and Windows 10's
                // invisible ones), the caption and the top border become client area for the bar to be drawn in
                auto&      Params      = *reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                const LONG OriginalTop = Params.rgrc[0].top;
                const LRESULT Result   = CallWindowProc(S.m_PrevProc, hWnd, Msg, wParam, lParam);
                if (Result != 0) return Result;
                Params.rgrc[0].top = OriginalTop;
                // Maximized, the window hangs over the monitor's edges by its frame: the bar starts where the monitor does
                if (IsZoomed(hWnd)) Params.rgrc[0].top += GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                return 0;
            }
            break;

        case WM_NCHITTEST:
        {
            // The sides and the bottom are still the default frame's
            if (const LRESULT Hit = CallWindowProc(S.m_PrevProc, hWnd, Msg, wParam, lParam); Hit != HTCLIENT) return Hit;
            if (S.m_Height <= 0) return HTCLIENT;

            POINT Pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(hWnd, &Pt);
            const float X = static_cast<float>(Pt.x);
            const float Y = static_cast<float>(Pt.y);

            // The top edge resizes, as it did when it was the native frame's
            if (!IsZoomed(hWnd) && Pt.y >= 0 && Pt.y < GetSystemMetrics(SM_CYFRAME))
            {
                RECT Client;
                GetClientRect(hWnd, &Client);
                const int Corner = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                if (Pt.x < Corner)                return HTTOPLEFT;
                if (Pt.x >= Client.right - Corner) return HTTOPRIGHT;
                return HTTOP;
            }
            if (Y >= S.m_Height) return HTCLIENT;
            for (const auto& Hole : S.m_Holes) if (Hole.Contains(X, Y)) return HTCLIENT;
            for (int i = 0; i < BUTTON_COUNT; ++i) if (S.m_Buttons[i].Contains(X, Y)) return ButtonHitCode(i);
            return HTCAPTION;
        }

        case WM_GETICON:
            if (S.m_hIcon) return reinterpret_cast<LRESULT>(S.m_hIcon);
            break;

        // The buttons are pressed here, not by DefWindowProc (it would draw the classic caption buttons over the bar)
        case WM_NCMOUSEMOVE:
        {
            S.m_Hot = ButtonOfHitCode(wParam);
            if (S.m_Pressed != BUTTON_NONE && S.m_Pressed != S.m_Hot) S.m_Pressed = BUTTON_NONE;
            TRACKMOUSEEVENT Track{ sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT, hWnd, 0 };
            TrackMouseEvent(&Track);
            // The mouse left the client area for the bar: ImGui must not keep the last thing it was over hovered
            if (!xgpu::virtual_input::Active() && ImGui::GetCurrentContext()) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            break;
        }
        case WM_NCMOUSELEAVE:
            S.m_Hot = S.m_Pressed = BUTTON_NONE;
            break;
        case WM_MOUSEMOVE:
            S.m_Hot = S.m_Pressed = BUTTON_NONE;
            break;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (const int Button = ButtonOfHitCode(wParam); Button != BUTTON_NONE)
            {
                S.m_Pressed = Button;
                return 0;
            }
            break;
        case WM_NCLBUTTONUP:
            if (const int Button = ButtonOfHitCode(wParam); Button != BUTTON_NONE)
            {
                // Through WM_SYSCOMMAND, as the native buttons do: the window animates, and Close goes the way Alt+F4 goes
                if (Button == S.m_Pressed)
                {
                    const WPARAM Command = Button == BUTTON_MINIMIZE ? SC_MINIMIZE
                                         : Button == BUTTON_CLOSE    ? SC_CLOSE
                                         : IsZoomed(hWnd)            ? SC_RESTORE
                                                                     : SC_MAXIMIZE;
                    PostMessage(hWnd, WM_SYSCOMMAND, Command, 0);
                }
                S.m_Pressed = BUTTON_NONE;
                return 0;
            }
            break;
        }
        return CallWindowProc(S.m_PrevProc, hWnd, Msg, wParam, lParam);
    }

    // Takes the OS caption away from the main window (once ImGui is up: the procedure reads its IO)
    inline void Install(xgpu::window& Window) noexcept
    {
        auto& S = State();
        if (S.m_hWnd) return;
        S.m_hWnd     = reinterpret_cast<HWND>(Window.getSystemWindowHandle());
        S.m_PrevProc = reinterpret_cast<WNDPROC>(SetWindowLongPtr(S.m_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&WindowProc)));
        S.m_hIcon    = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_XLION_ICON), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE));
        if (!S.m_hIcon)
            S.m_hIcon = static_cast<HICON>(LoadImageW(nullptr, BrandAssetPath(L"xlion_icon.ico").c_str(), IMAGE_ICON, 0, 0, LR_LOADFROMFILE | LR_DEFAULTSIZE));
        if (S.m_hIcon)
        {
            SendMessageW(S.m_hWnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(S.m_hIcon));
            SendMessageW(S.m_hWnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(S.m_hIcon));
            SetClassLongPtrW(S.m_hWnd, GCLP_HICON, reinterpret_cast<LONG_PTR>(S.m_hIcon));
            SetClassLongPtrW(S.m_hWnd, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(S.m_hIcon));
        }
        // The frame is asked for again: the client area grows by the caption, WM_SIZE tells xGPU (a new swap chain)
        SetWindowPos(S.m_hWnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // Before the window goes: its procedure is xGPU's again
    inline void Uninstall() noexcept
    {
        auto& S = State();
        if (S.m_hWnd == nullptr) return;
        SetWindowLongPtr(S.m_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(S.m_PrevProc));
        if (S.m_hIcon)
        {
            SetClassLongPtrW(S.m_hWnd, GCLP_HICON, 0);
            SetClassLongPtrW(S.m_hWnd, GCLP_HICONSM, 0);
            DestroyIcon(S.m_hIcon);
            S.m_hIcon = nullptr;
        }
        S.m_hWnd     = nullptr;
        S.m_PrevProc = nullptr;
        S.m_Height   = 0;
    }
#elif defined(XLION_LINUX_GUI)
    //
    // Linux (X11): the window manager's decoration is taken away and the bar does what it did, through the window manager (EWMH, xlion_linux_gui.cpp):
    // a press on the bar moves the window, a double click maximizes, the edges resize, the buttons minimize, maximize and close. There is no
    // non-client hit-test as on Windows: the bar reads the mouse from ImGui, once a frame, before ImGui's windows do.
    //
    inline void Install(xgpu::window& Window) noexcept
    {
        auto& S = State();
        if (S.m_XWindow) return;
        S.m_XWindow = static_cast<unsigned long>(Window.getSystemWindowHandle());
        xlion::linux_gui::SetUndecorated(S.m_XWindow);
    }

    inline void Uninstall() noexcept
    {
        auto& S = State();
        S.m_XWindow = 0;
        S.m_Height  = 0;
    }

    // The mouse on the bar and on the window's edges (the last frame's rectangles, as the Windows hit-test has them)
    inline void Input(xgpu::window& Window, const ImGuiViewport& Viewport) noexcept
    {
        auto& S = State();
        if (S.m_XWindow == 0) return;
        if (--S.m_StateFrames <= 0) { S.m_bMaximized = xlion::linux_gui::IsMaximized(S.m_XWindow); S.m_StateFrames = 15; }
        if (S.m_Height <= 0) return;

        ImGuiIO& IO = ImGui::GetIO();
        const float X = IO.MousePos.x - Viewport.Pos.x;
        const float Y = IO.MousePos.y - Viewport.Pos.y;
        const bool  bInside = IO.MousePos.x != -FLT_MAX && X >= 0 && Y >= 0 && X < Viewport.Size.x && Y < Viewport.Size.y;
        bool bHole = false;
        for (const auto& Hole : S.m_Holes) bHole |= Hole.Contains(X, Y);

        // The edges resize (a border as wide as Windows' frame), not when maximized
        int Edge = -1;
        if (bInside && !bHole && !S.m_bMaximized)
        {
            constexpr float Border = 6.0f, Corner = 16.0f;
            const bool bL = X < Border, bR = X >= Viewport.Size.x - Border, bT = Y < Border, bB = Y >= Viewport.Size.y - Border;
            const bool bCL = X < Corner, bCR = X >= Viewport.Size.x - Corner, bCT = Y < Corner, bCB = Y >= Viewport.Size.y - Corner;
            if      ((bT && bCL) || (bL && bCT)) Edge = 0;
            else if ((bT && bCR) || (bR && bCT)) Edge = 2;
            else if ((bB && bCR) || (bR && bCB)) Edge = 4;
            else if ((bB && bCL) || (bL && bCB)) Edge = 6;
            else if (bT) Edge = 1;
            else if (bR) Edge = 3;
            else if (bB) Edge = 5;
            else if (bL) Edge = 7;
        }

        int Hot = BUTTON_NONE;
        if (bInside && !bHole && Edge < 0 && Y < S.m_Height)
            for (int i = 0; i < BUTTON_COUNT; ++i) if (S.m_Buttons[i].Contains(X, Y)) Hot = i;
        S.m_Hot = Hot;
        if (S.m_Pressed != BUTTON_NONE && S.m_Pressed != Hot) S.m_Pressed = BUTTON_NONE;

        if (Edge >= 0)
        {
            static constexpr ImGuiMouseCursor Cursors[] = { ImGuiMouseCursor_ResizeNWSE, ImGuiMouseCursor_ResizeNS, ImGuiMouseCursor_ResizeNESW, ImGuiMouseCursor_ResizeEW
                                                          , ImGuiMouseCursor_ResizeNWSE, ImGuiMouseCursor_ResizeNS, ImGuiMouseCursor_ResizeNESW, ImGuiMouseCursor_ResizeEW };
            ImGui::SetMouseCursor(Cursors[Edge]);
        }

        int RootX = 0, RootY = 0;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            if (Edge >= 0)
            {
                if (xlion_gui_GetCursorPos && xlion_gui_GetCursorPos(&RootX, &RootY)) { Window.releaseMouseCapture(); xlion::linux_gui::BeginMoveResize(S.m_XWindow, Edge, RootX, RootY); }
            }
            else if (Hot != BUTTON_NONE) S.m_Pressed = Hot;
            else if (bInside && !bHole && Y < S.m_Height)
            {
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { xlion::linux_gui::ToggleMaximized(S.m_XWindow); S.m_StateFrames = 0; }
                else if (xlion_gui_GetCursorPos && xlion_gui_GetCursorPos(&RootX, &RootY)) { Window.releaseMouseCapture(); xlion::linux_gui::BeginMoveResize(S.m_XWindow, 8, RootX, RootY); }
            }
        }
        else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && S.m_Pressed != BUTTON_NONE)
        {
            if (S.m_Pressed == Hot)
            {
                if      (Hot == BUTTON_MINIMIZE) xlion::linux_gui::Minimize(S.m_XWindow);
                else if (Hot == BUTTON_MAXIMIZE) { xlion::linux_gui::ToggleMaximized(S.m_XWindow); S.m_StateFrames = 0; }
                else if (Hot == BUTTON_CLOSE)    xlion::linux_gui::Close(S.m_XWindow);
            }
            S.m_Pressed = BUTTON_NONE;
        }
    }
#endif

    inline std::unique_ptr<xgpu::texture> LoadBrandTexture(xgpu::device& Device) noexcept
    {
        auto pTexture = std::make_unique<xgpu::texture>();
        xbitmap Bitmap;
        const auto Path = BrandTexturePath();
        const std::wstring PathWide = Path.wstring();
        if (xbmp::tools::loader::LoadSTDImage(Bitmap, PathWide))
        {
            std::fprintf(stderr, "xLION: unable to load the brand texture\n");
            return {};
        }
        if (xgpu::tools::bitmap::Create(*pTexture, Device, Bitmap))
        {
            std::fprintf(stderr, "xLION: unable to create the brand texture\n");
            return {};
        }
        return pTexture;
    }

    namespace details
    {
        inline ImU32 Color(int R, int G, int B, int A = 255) noexcept { return IM_COL32(R, G, B, A); }

        // The rate's color: green at a smooth frame rate, amber when it can be felt, red when it is a slideshow
        inline ImU32 FpsColor(float Fps, int Alpha = 255) noexcept
        {
            return Fps >= 50 ? Color(0x4C, 0xC3, 0x8A, Alpha)
                 : Fps >= 30 ? Color(0xE5, 0xB5, 0x47, Alpha)
                             : Color(0xE5, 0x53, 0x4B, Alpha);
        }

        struct glyph_run
        {
            const char* m_pText;
            ImU32       m_Top;                              // the run's gradient, top to bottom
            ImU32       m_Bottom;
        };

        inline float RunWidth(ImFont* pFont, float Size, const glyph_run* pRuns, int Count, float Tracking) noexcept
        {
            float Width = 0;
            int   Glyphs = 0;
            for (int r = 0; r < Count; ++r)
                for (const char* p = pRuns[r].m_pText; *p; ++p, ++Glyphs)
                    Width += pFont->CalcTextSizeA(Size, FLT_MAX, 0, p, p + 1).x;
            return Width + Tracking * (Glyphs > 0 ? Glyphs - 1 : 0);
        }

        // The wordmark: letter-spaced, each run shaded top to bottom, over a soft shadow
        inline void DrawWordmark(ImDrawList& DL, ImFont* pFont, float Size, ImVec2 Pos, const glyph_run* pRuns, int Count, float Tracking) noexcept
        {
            for (int Pass = 0; Pass < 2; ++Pass)
            {
                float X = Pos.x;
                for (int r = 0; r < Count; ++r)
                {
                    const int VtxStart = DL.VtxBuffer.Size;
                    for (const char* p = pRuns[r].m_pText; *p; ++p)
                    {
                        if (Pass == 0) DL.AddText(pFont, Size, ImVec2(X + 1.0f, Pos.y + 1.0f), Color(0, 0, 0, 150), p, p + 1);
                        else           DL.AddText(pFont, Size, ImVec2(X, Pos.y), IM_COL32_WHITE, p, p + 1);
                        X += pFont->CalcTextSizeA(Size, FLT_MAX, 0, p, p + 1).x + Tracking;
                    }
                    if (Pass == 1)
                        ImGui::ShadeVertsLinearColorGradientKeepAlpha(&DL, VtxStart, DL.VtxBuffer.Size, ImVec2(0, Pos.y + Size * 0.15f), ImVec2(0, Pos.y + Size * 0.95f), pRuns[r].m_Top, pRuns[r].m_Bottom);
                }
            }
        }

        // The frame rate over the last seconds: a filled area under its line, scaled to at least 60
        inline void DrawFpsGraph(ImDrawList& DL, const fps_history& History, ImVec2 Min, ImVec2 Max) noexcept
        {
            const float W = Max.x - Min.x;
            const float H = Max.y - Min.y;
            DL.AddRectFilled(Min, Max, Color(0x14, 0x14, 0x14), 2.0f);

            float Top = 60;
            for (int i = 0; i < History.m_Filled; ++i) Top = ImMax(Top, History.Sample(i));
            Top *= 1.1f;

            // 60 frames a second, as a reference
            const float Y60 = Max.y - H * (60.0f / Top);
            DL.AddLine(ImVec2(Min.x + 1, Y60), ImVec2(Max.x - 1, Y60), Color(0xFF, 0xFF, 0xFF, 28));

            const int N = ImMin(History.m_Filled, static_cast<int>(W) - 2);
            if (N < 2) return;
            ImVec2 Line[fps_history::count_v];
            for (int i = 0; i < N; ++i)
            {
                const float Fps = History.Sample(N - 1 - i);                  // oldest on the left
                const float X   = Max.x - 1 - static_cast<float>(N - 1 - i);
                const float Y   = Max.y - 1 - (H - 2) * ImClamp(Fps / Top, 0.0f, 1.0f);
                DL.AddRectFilled(ImVec2(X - 1, Y), ImVec2(X, Max.y - 1), FpsColor(Fps, 60));
                Line[i] = ImVec2(X - 0.5f, Y);
            }
            DL.AddPolyline(Line, N, FpsColor(History.Current()), ImDrawFlags_None, 1.0f);
        }

        // The caption buttons without Segoe MDL2 (Linux has no such font): the same four shapes, drawn
        inline void DrawCaptionGlyph(ImDrawList& DL, int Button, bool bRestore, ImVec2 Center, float Half, ImU32 Color) noexcept
        {
            const float  H = ImMax(Half, 4.0f);
            const ImVec2 C(Center.x + 0.5f, Center.y + 0.5f);          // on the pixel centers: crisp 1-pixel lines
            if (Button == BUTTON_MINIMIZE) DL.AddLine(ImVec2(C.x - H, C.y), ImVec2(C.x + H, C.y), Color, 1.0f);
            else if (Button == BUTTON_CLOSE)
            {
                DL.AddLine(ImVec2(C.x - H, C.y - H), ImVec2(C.x + H, C.y + H), Color, 1.0f);
                DL.AddLine(ImVec2(C.x - H, C.y + H), ImVec2(C.x + H, C.y - H), Color, 1.0f);
            }
            else if (!bRestore) DL.AddRect(ImVec2(C.x - H, C.y - H), ImVec2(C.x + H, C.y + H), Color, 0.0f, 0, 1.0f);
            else
            {
                const float O = ImFloor(H * 0.4f);
                DL.AddRect(ImVec2(C.x - H, C.y - H + O), ImVec2(C.x + H - O, C.y + H), Color, 0.0f, 0, 1.0f);
                DL.AddLine(ImVec2(C.x - H + O, C.y - H + O), ImVec2(C.x - H + O, C.y - H), Color, 1.0f);
                DL.AddLine(ImVec2(C.x - H + O, C.y - H), ImVec2(C.x + H, C.y - H), Color, 1.0f);
                DL.AddLine(ImVec2(C.x + H, C.y - H), ImVec2(C.x + H, C.y + H - O), Color, 1.0f);
                DL.AddLine(ImVec2(C.x + H, C.y + H - O), ImVec2(C.x + H - O, C.y + H - O), Color, 1.0f);
            }
        }

        inline void DrawBrandFallback(ImDrawList& DL, ImVec2 Min, float Size, bool bFocused) noexcept
        {
            const float S = Size / 24.0f;
            const auto P = [&](float X, float Y) { return ImVec2(Min.x + X * S, Min.y + Y * S); };
            const ImU32 Dark = Color(0x08, 0x09, 0x0B, 255);
            const ImU32 Gold = bFocused ? Color(0xFF, 0xB3, 0x0A) : Color(0xA9, 0x75, 0x16);
            const ImU32 Light = bFocused ? Color(0xFF, 0xE0, 0x54) : Color(0xC0, 0x9A, 0x45);
            const ImU32 Orange = bFocused ? Color(0xF0, 0x5A, 0x08) : Color(0xA9, 0x46, 0x0B);
            const ImU32 Black = Color(0x05, 0x06, 0x07);
            const ImU32 White = bFocused ? Color(0xE9, 0xF5, 0xFF) : Color(0x9A, 0xA5, 0xB2);

            DL.AddRectFilled(Min, ImVec2(Min.x + Size, Min.y + Size), Dark, Size * 0.22f);
            DL.AddTriangleFilled(P(2, 8), P(5, 2), P(10, 6), Gold);
            DL.AddTriangleFilled(P(14, 6), P(19, 2), P(22, 8), Gold);
            DL.AddTriangleFilled(P(3, 9), P(7, 5), P(12, 8), Orange);
            DL.AddTriangleFilled(P(12, 8), P(17, 5), P(21, 9), Orange);
            DL.AddTriangleFilled(P(4, 9), P(12, 6), P(20, 9), Light);
            DL.AddTriangleFilled(P(4, 9), P(8, 19), P(12, 22), Gold);
            DL.AddTriangleFilled(P(20, 9), P(16, 19), P(12, 22), Orange);
            DL.AddTriangleFilled(P(7, 9), P(12, 7), P(17, 9), Light);
            DL.AddTriangleFilled(P(7, 9), P(10, 15), P(12, 18), Gold);
            DL.AddTriangleFilled(P(17, 9), P(14, 15), P(12, 18), Orange);
            DL.AddTriangleFilled(P(9, 12), P(12, 10), P(15, 12), Black);
            DL.AddTriangleFilled(P(9, 12), P(11, 14), P(12, 13), Black);
            DL.AddTriangleFilled(P(15, 12), P(13, 14), P(12, 13), Black);
            DL.AddCircleFilled(P(9.5f, 9.5f), 1.0f * S, White);
            DL.AddCircleFilled(P(14.5f, 9.5f), 1.0f * S, White);
            DL.AddCircleFilled(P(9.5f, 9.5f), 0.42f * S, Black);
            DL.AddCircleFilled(P(14.5f, 9.5f), 0.42f * S, Black);
        }
    }

    // Once a frame, right after BeginRendering (the bar reserves its height at the top of the main viewport, from the next frame on)
    // CompileRemaining / CompileFailed: the resource compile queue now (compiling + waiting, failed)
    inline void Draw(xgpu::window& Window, const std::wstring& ProjectPath, const xgpu::texture* pBrandIcon = nullptr, std::size_t CompileRemaining = 0, std::size_t CompileFailed = 0, std::size_t CompileWarnings = 0) noexcept
    {
        auto& S = State();
        S.m_Fps.Frame();
        S.m_Compile.Update(CompileRemaining, CompileFailed, CompileWarnings);

        // AI-only input (Tomas, 2026-10-29): while an AI or a test drives the editor (XEDITOR_VIRTUAL_INPUT, VirtualInput -On) the
        // person's mouse and keys are ignored - a stray click cannot disturb the run - all but Esc, which hands them back. The command
        // pipe works in either mode
#if defined(_WIN32)
        {
            // (the person's key, our window in front or under the mouse: in AI-only input the window never takes the focus - a click on
            // it does not bring it to the front - so the front alone missed every Esc)
            const auto Ours = [](HWND h) { DWORD Pid = 0; if (h) GetWindowThreadProcessId(h, &Pid); return h && Pid == GetCurrentProcessId(); };
            POINT Cursor{};
            const bool bOver = GetCursorPos(&Cursor) && Ours(WindowFromPoint(Cursor));
            const bool bEsc  = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0 && (Ours(GetForegroundWindow()) || bOver);
            if (bEsc && !S.m_bEscWas && xgpu::virtual_input::Active())
            {
                xgpu::virtual_input::SetActive(false);
                // ... and the window under the mouse comes to the front (an undocked panel too: it was made not to, WS_EX_NOACTIVATE)
                if (const HWND h = bOver ? GetAncestor(WindowFromPoint(Cursor), GA_ROOT) : GetForegroundWindow(); Ours(h))
                {
                    SetWindowLongPtrW(h, GWL_EXSTYLE, GetWindowLongPtrW(h, GWL_EXSTYLE) & ~LONG_PTR(WS_EX_NOACTIVATE));
                    SetForegroundWindow(h);
                }
            }
            S.m_bEscWas = bEsc;
        }
#endif
        const bool bAIInput = xgpu::virtual_input::Active();

#if defined(_WIN32)
        // The window can come to the front exactly while the person's input counts, whoever changed that (Esc, VirtualInput, the start): with
        // WS_EX_NOACTIVATE left on, a click reaches it and the keys do not, and the Game window gives its input back a frame after the click
        if (const HWND h = reinterpret_cast<HWND>(Window.getSystemWindowHandle()); h && S.m_bAIInput != bAIInput)
        {
            const LONG_PTR Style = GetWindowLongPtrW(h, GWL_EXSTYLE);
            SetWindowLongPtrW(h, GWL_EXSTYLE, bAIInput ? Style | WS_EX_NOACTIVATE : Style & ~LONG_PTR(WS_EX_NOACTIVATE));
        }
#endif

        // The taskbar and Alt+Tab say the same thing as the bar
        if (S.m_ProjectName.empty() || S.m_ProjectPath != ProjectPath || S.m_bAIInput != bAIInput)
        {
            S.m_ProjectPath = ProjectPath;
            S.m_ProjectName = ProjectName(ProjectPath);
            S.m_bAIInput    = bAIInput;
            Window.setTitle("xLION: " + S.m_ProjectName + (bAIInput ? " - AI Only Input - Esc to exit" : ""));
        }

        ImGuiIO&      IO       = ImGui::GetIO();
        ImFont*       pText    = IO.FontDefault ? IO.FontDefault : ImGui::GetFont();
        ImFont*       pLarge   = xgpu::tools::imgui::getLargeEmphasisFont();
        if (pLarge == nullptr) pLarge = pText;
        const float   TextSize  = pText->LegacySize;
        const float   LargeSize = pLarge->LegacySize;
        const float   Height    = ImFloor(LargeSize + 8.0f);
        const bool    bFocused  = Window.isFocused();

        // The tab strip's own backdrop (LevelEditor_Theme.h: TitleBg/TitleBgActive == TabDimmed/Tab): the bar and the strip are one band
        const ImVec4& Bg = ImGui::GetStyle().Colors[bFocused ? ImGuiCol_TitleBgActive : ImGuiCol_TitleBg];

        ImGuiViewport* pViewport = ImGui::GetMainViewport();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,    ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Bg);
        constexpr ImGuiWindowFlags Flags = ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings
                                         | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav;
        const bool bOpen = ImGui::BeginViewportSideBar("##xLIONTitleBar", pViewport, ImGuiDir_Up, Height, Flags);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        if (!bOpen)
        {
            ImGui::End();
            return;
        }

        ImGuiWindow* pBar  = ImGui::GetCurrentWindow();
        ImDrawList&  DL    = *pBar->DrawList;
        const ImVec2 Min   = pBar->Pos;
        const float  Width = pBar->Size.x;
        const float  MidY  = Min.y + Height * 0.5f;

        const ImU32 TextBright = ImGui::GetColorU32(bFocused ? ImVec4(0.93f, 0.93f, 0.93f, 1.0f) : ImVec4(0.60f, 0.60f, 0.60f, 1.0f));
        const ImU32 TextDim    = ImGui::GetColorU32(bFocused ? ImVec4(0.62f, 0.62f, 0.62f, 1.0f) : ImVec4(0.45f, 0.45f, 0.45f, 1.0f));

        //
        // Caption buttons, far right: 46 pixels each, the bar's whole height (the Windows 11 sizes)
        //
        constexpr float ButtonWidth = 46.0f;
        const float     ButtonsX    = Min.x + Width - ButtonWidth * static_cast<float>(BUTTON_COUNT);
#if defined(_WIN32)
        const bool bMaximized = S.m_hWnd && IsZoomed(S.m_hWnd);
#elif defined(XLION_LINUX_GUI)
        Input(Window, *pViewport);
        const bool bMaximized = S.m_bMaximized;
#else
        const bool bMaximized = false;
#endif
        {
            static constexpr const char* Glyphs[BUTTON_COUNT] = { "\xEE\xA4\xA1", "\xEE\xA4\xA2", "\xEE\xA2\xBB" };   // Segoe MDL2: ChromeMinimize E921, ChromeMaximize E922, ChromeClose E8BB
            static constexpr const char* RestoreGlyph         = "\xEE\xA4\xA3";                                          // ChromeRestore E923
            for (int i = 0; i < BUTTON_COUNT; ++i)
            {
                const ImVec2 BMin(ButtonsX + ButtonWidth * i, Min.y);
                const ImVec2 BMax(BMin.x + ButtonWidth, Min.y + Height);
                S.m_Buttons[i] = { BMin.x - pViewport->Pos.x, BMin.y - pViewport->Pos.y, BMax.x - pViewport->Pos.x, BMax.y - pViewport->Pos.y };

                const bool bHot     = S.m_Hot == i;
                const bool bPressed = bHot && S.m_Pressed == i;
                ImU32      Glyph    = TextBright;
                if (i == BUTTON_CLOSE && bHot)
                {
                    DL.AddRectFilled(BMin, BMax, bPressed ? details::Color(0x94, 0x1F, 0x14) : details::Color(0xC4, 0x2B, 0x1C));
                    Glyph = IM_COL32_WHITE;
                }
                else if (bHot) DL.AddRectFilled(BMin, BMax, details::Color(0xFF, 0xFF, 0xFF, bPressed ? 16 : 26));

                const char*  pGlyph = (i == BUTTON_MAXIMIZE && bMaximized) ? RestoreGlyph : Glyphs[i];
                if (pText->IsGlyphInFont(0xE921))
                {
                    const ImVec2 GSize  = pText->CalcTextSizeA(TextSize, FLT_MAX, 0, pGlyph);
                    DL.AddText(pText, TextSize, ImVec2(ImFloor(BMin.x + (ButtonWidth - GSize.x) * 0.5f), ImFloor(MidY - GSize.y * 0.5f)), Glyph, pGlyph);
                }
                else details::DrawCaptionGlyph(DL, i, i == BUTTON_MAXIMIZE && bMaximized, ImVec2(ImFloor(BMin.x + ButtonWidth * 0.5f), ImFloor(MidY)), ImFloor(TextSize * 0.45f), Glyph);
            }
        }

        //
        // The wordmark, in the middle of the window
        //
        constexpr float Tracking = 2.0f;
        const details::glyph_run Runs[] =
        {
            { "x",    bFocused ? details::Color(0x9C, 0xC8, 0xFF) : details::Color(0x7A, 0x8C, 0xA3), bFocused ? details::Color(0x3A, 0x79, 0xBB) : details::Color(0x4A, 0x5A, 0x6E) },
            { "LION", bFocused ? details::Color(0xFF, 0xFF, 0xFF) : details::Color(0xA0, 0xA0, 0xA0), bFocused ? details::Color(0xB4, 0xB4, 0xB4) : details::Color(0x78, 0x78, 0x78) },
        };
        const float  MarkWidth = details::RunWidth(pLarge, LargeSize, Runs, IM_ARRAYSIZE(Runs), Tracking);
        const ImVec2 MarkPos(ImFloor(Min.x + (Width - MarkWidth) * 0.5f), ImFloor(MidY - LargeSize * 0.5f));
        details::DrawWordmark(DL, pLarge, LargeSize, MarkPos, Runs, IM_ARRAYSIZE(Runs), Tracking);

        //
        // The frame rate, right of the wordmark: the number (a fixed width, so it does not shake) and its last seconds
        //
        {
            constexpr float GraphWidth  = fps_history::count_v;
            const float     GraphHeight = ImFloor(Height * 0.5f);
            const float     Fps         = S.m_Fps.Current();
            char            Number[16];
            std::snprintf(Number, sizeof(Number), "%d", static_cast<int>(Fps + 0.5f));
            const float NumberWidth = pText->CalcTextSizeA(TextSize, FLT_MAX, 0, "000").x;
            const float LabelWidth  = pText->CalcTextSizeA(TextSize, FLT_MAX, 0, " FPS").x;
            const float X0          = MarkPos.x + MarkWidth + 20.0f;
            const float X1          = X0 + NumberWidth + LabelWidth + 8.0f + GraphWidth;
            if (X1 + 12.0f < ButtonsX)                                         // a narrow window: no room for it before the buttons
            {
                const float TextY = ImFloor(MidY - TextSize * 0.5f);
                const float NumW  = pText->CalcTextSizeA(TextSize, FLT_MAX, 0, Number).x;
                DL.AddText(pText, TextSize, ImVec2(X0 + NumberWidth - NumW, TextY), S.m_Fps.m_Filled ? details::FpsColor(Fps) : TextDim, Number);
                DL.AddText(pText, TextSize, ImVec2(X0 + NumberWidth, TextY), TextDim, " FPS");
                const ImVec2 GMin(X0 + NumberWidth + LabelWidth + 8.0f, ImFloor(MidY - GraphHeight * 0.5f));
                details::DrawFpsGraph(DL, S.m_Fps, GMin, ImVec2(GMin.x + GraphWidth, GMin.y + GraphHeight));

                //
                // The compile queue, right of the graph (Tomas 2026-11-19): "Compiling 93" (resources compiling + waiting), a bar and
                // "12%" of the batch done; right of it "20 failed" in red and "3 warnings" in amber. Nothing when idle and clean
                //
                const auto& C = S.m_Compile;
                if (C.m_Remaining || C.m_Failed || C.m_Warnings)
                {
                    constexpr float BarWidth = 96.0f, Gap = 8.0f;
                    const float     Done     = C.m_Total ? static_cast<float>(C.m_Total - C.m_Remaining) / static_cast<float>(C.m_Total) : 0.0f;
                    char Label[48] = "", Pct[8] = "", Fail[32] = "", Warn[32] = "";
                    if (C.m_Remaining) { std::snprintf(Label, sizeof(Label), "Compiling %zu", C.m_Remaining);
                                         std::snprintf(Pct, sizeof(Pct), "%d%%", static_cast<int>(Done * 100.0f)); }
                    if (C.m_Failed)      std::snprintf(Fail, sizeof(Fail), "%zu failed", C.m_Failed);
                    if (C.m_Warnings)    std::snprintf(Warn, sizeof(Warn), "%zu warning%s", C.m_Warnings, C.m_Warnings == 1 ? "" : "s");
                    const auto  W    = [&](const char* s) { return *s ? pText->CalcTextSizeA(TextSize, FLT_MAX, 0, s).x + Gap * 2.0f : 0.0f; };
                    const float CX0  = X1 + 16.0f;
                    const float BarW = C.m_Remaining ? BarWidth + Gap : 0.0f;
                    // each part only while it fits before the buttons, in this order (2026-11-19: all-or-nothing hid the whole status in a
                    // 1272 px window as soon as a failure and a warning joined the compile count)
                    const float Limit = ButtonsX - 12.0f;
                    float       X     = CX0;
                    bool        bRoom = true;
                    const auto  Fits  = [&](float w) { return bRoom = bRoom && X + w - Gap <= Limit; };
                    const auto  Text  = [&](const char* s, ImU32 Col) { if (*s && Fits(W(s))) { DL.AddText(pText, TextSize, ImVec2(X, TextY), Col, s); X += W(s); } };
                    Text(Label, TextBright);
                    if (C.m_Remaining && Fits(BarW))
                    {
                        const ImVec2 BMin(X - Gap, ImFloor(MidY - 3.0f));
                        const ImVec2 BMax(BMin.x + BarWidth, BMin.y + 6.0f);
                        DL.AddRectFilled(BMin, BMax, details::Color(0xFF, 0xFF, 0xFF, 30), 3.0f);
                        DL.AddRectFilled(BMin, ImVec2(BMin.x + ImMax(6.0f, BarWidth * Done), BMax.y), details::Color(0x3A, 0x9B, 0xE8), 3.0f);
                        X = BMax.x + Gap;
                    }
                    Text(Pct,  TextDim);
                    Text(Fail, IM_COL32(235, 90, 80, 255));
                    Text(Warn, IM_COL32(230, 180, 60, 255));
                }
            }
        }

        //
        // "Project: <project>", left; cut short before it reaches the wordmark
        //
        {
            const float TextY = ImFloor(MidY - TextSize * 0.5f);
            const float X0    = Min.x + 10.0f;
            // The source artwork has a small visual margin inside its rounded square. Let the
            // bitmap use almost the full bar height so the visible lion matches neighboring icons.
            const float IconSize = ImFloor(ImMin(Height - 2.0f, 28.0f));
            const float TextX = X0 + IconSize + 8.0f;
            const ImVec2 IconMin(ImFloor(X0), ImFloor(MidY - IconSize * 0.5f));
            const ImVec2 IconMax(IconMin.x + IconSize, IconMin.y + IconSize);
            if (pBrandIcon)
                DL.AddImage((ImTextureRef)(void*)pBrandIcon, IconMin, IconMax, ImVec2(0, 0), ImVec2(1, 1));
            else
                details::DrawBrandFallback(DL, IconMin, IconSize, bFocused);
            DL.PushClipRect(ImVec2(TextX, Min.y), ImVec2(ImMax(TextX, MarkPos.x - 16.0f), Min.y + Height), true);
            DL.AddText(pText, TextSize, ImVec2(TextX, TextY), TextDim, "Project:");
            const float Prefix = pText->CalcTextSizeA(TextSize, FLT_MAX, 0, "Project: ").x;
            DL.AddText(pText, TextSize, ImVec2(TextX + Prefix, TextY), TextBright, S.m_ProjectName.c_str());
            if (S.m_bAIInput)
            {
                const float NameW = pText->CalcTextSizeA(TextSize, FLT_MAX, 0, S.m_ProjectName.c_str()).x;
                DL.AddText(pText, TextSize, ImVec2(TextX + Prefix + NameW + 16.0f, TextY), IM_COL32(255, 120, 80, 255), "AI Only Input - Esc to exit");
            }
            DL.PopClipRect();
        }

        S.m_Height = Height;

        //
        // The ImGui windows in front of the bar that take the mouse (popups, floating panels moved over it): there the mouse is ImGui's, not the caption's.
        // Their rectangles as of now - at worst a frame old for the ones not drawn yet this frame.
        //
        S.m_Holes.clear();
        {
            ImGuiContext& G = *ImGui::GetCurrentContext();
            bool bAbove = false;
            for (ImGuiWindow* pW : G.Windows)
            {
                if (pW == pBar) { bAbove = true; continue; }
                if (!bAbove || !(pW->Active || pW->WasActive) || pW->Hidden || pW->Viewport != pBar->Viewport) continue;
                if (pW->Flags & ImGuiWindowFlags_NoMouseInputs) continue;              // a tooltip, a toast: the mouse goes through them anyway
                if (pW->Pos.y >= Min.y + Height || pW->Pos.y + pW->Size.y <= Min.y) continue;
                S.m_Holes.push_back({ pW->Pos.x - pViewport->Pos.x, pW->Pos.y - pViewport->Pos.y, pW->Pos.x + pW->Size.x - pViewport->Pos.x, pW->Pos.y + pW->Size.y - pViewport->Pos.y });
            }
        }

        ImGui::End();
    }
}
