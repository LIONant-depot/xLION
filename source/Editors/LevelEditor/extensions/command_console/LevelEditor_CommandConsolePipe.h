#ifndef LevelEditor_COMMAND_CONSOLE_PIPE_H



#define LevelEditor_COMMAND_CONSOLE_PIPE_H



#pragma once



#include "dependencies/xeditor/include/xeditor/host.h"
#if !defined(_WIN32)
#include "source/Platform/xlion_console_socket_posix.h"
#endif







// Named-pipe server - phase 5 of documentation/Editors/LevelEditor/command_undo_system_plan.md. Near-direct port of



// E27_NodeOS's own command_console_pipe_bridge/CommandConsolePipeThreadMain/PumpCommandConsolePipe/



// ProcessConsoleCommand (source/Examples/E27_NodeOS/Editor/NodeOS_UI_CommandConsole.h) - lets an



// external process (a script, an AI, xeditorcli) drive LevelEditor through the SAME



// xundo::history::Route() dispatch every phase 1-4 command is already registered with



// ("LevelEditor/Edit/SetProperty -Scene ... -Id ... ", "LevelEditor/Query/..."), with zero UI automation.



//



// Deliberately does NOT port E27's own DrawCommandConsolePanel (the in-app ImGui text box +



// autocomplete + colored TextEditor log) - that's phase 6's job, once there's an actual UI worth



// building around this. xeditor::log_entry/xeditor::log_source (now xeditor::log_entry/



// xeditor::log_source - moved to commands/LevelEditor_CommandContext.h so xeditor::Run(), a phase 1



// foundational helper, can log a UI-driven command into the SAME log too) are ported now anyway (not



// deferred) because PumpCommandConsolePipe already needs somewhere to append what a pipe-driven



// command did - phase 6 just needs to RENDER the same log this phase already produces, not invent it.



//



// Threading model, same as E27's own (see CommandConsolePipeThreadMain's own comment for the full



// reasoning): the pipe thread only ever reads request text and hands it to the main thread via



// command_console_pipe_bridge (mutex + condition_variable) - Route() ultimately calls into command



// Redo()/Query() implementations that read/mutate the SAME GameMgr/Scene state the main thread draws



// and edits every frame, so actually dispatching a command must happen on the main thread, once per



// frame, via PumpCommandConsolePipe - never on this background thread.



#include <windows.h>



#include <thread>



#include <mutex>



#include <condition_variable>



#include "dependencies/xundo/source/xundo_history.h"



#include "plugins/xlevel.plugin/source/Editor/xlevel_command_context.h"







namespace level_editor



{

















    // Shared by the named-pipe server (below) and, once it exists, phase 6's own Command Console



    // panel - one place implementing "help"/"<cmd> -h"/plain routing, so a pipe-driven command



    // behaves identically to one typed into a future UI, not a second, silently-drifting copy of the



    // same dispatch logic. Direct port of E27_NodeOS's own ProcessConsoleCommand.



    inline std::string ProcessConsoleCommand(std::string_view Cmd, xundo::history& History, const std::vector<xundo::history::routable_command>& Routable, xeditor::host* pHost = nullptr)



    {



        std::string Out;



        // Level is a normal host.m_Sessions entry now (xeditor::open_resource_editors, same as Texture) -
        // xeditor::host::dispatch()'s own Name\Command resolves it by display name on its own; the legacy
        // "LevelEditor/Edit/..." / "LevelEditor/Query/..." xundo::history::Route() fallback this used to keep
        // for old scripts is gone along with LevelEditorHistory's "LevelEditor" registration
        // (LevelEditor_AppInit.h no longer calls AddSystem for it).
        // Help that comes back as text (2026-12-30, for an AI that knows only this command line): "help" and "?" list every
        // command with its one line; "help Name", "? Name", "Name -h" and "Name --help" say what that one command takes.
        // (The commands' own "-h" prints to std::cout, which nobody at the pipe sees, and a missing option was answered first.)
        if (pHost)
        {
            std::string_view Line = Cmd;
            while (!Line.empty() && (Line.back() == '\n' || Line.back() == '\r' || Line.back() == ' ')) Line.remove_suffix(1);
            std::string_view Asked; bool bHelp = false;
            if (Line == "help" || Line == "Help" || Line == "?") bHelp = true;
            else if (Line.starts_with("help ") || Line.starts_with("Help ")) { bHelp = true; Asked = Line.substr(5); }
            else if (Line.starts_with("? ")) { bHelp = true; Asked = Line.substr(2); }
            else if (Line.find(' ') != std::string_view::npos && Line.find('"') == std::string_view::npos && (Line.ends_with(" -h") || Line.ends_with(" --help") || Line.ends_with(" --h")))
            { bHelp = true; Asked = Line.substr(0, Line.find(' ')); }
            while (!Asked.empty() && Asked.front() == ' ') Asked.remove_prefix(1);
            if (bHelp)
            {
                const auto All = pHost->routable_commands();
                if (Asked.empty())
                {
                    Out = "Every command, one line each. 'help Name' says what one command takes. A command of an open editor is written Editor\\Command (the editors are at the end; 'list' names them).\n";
                    for (auto& C : All)
                    {
                        // one line: the help up to its "Usage:"
                        std::string_view H = C.m_Help; if (const auto U = H.find(" Usage:"); U != std::string_view::npos) H = H.substr(0, U);
                        if (const auto N = H.find('\n'); N != std::string_view::npos) H = H.substr(0, N);
                        Out += H.empty() ? C.m_FullName + "\n" : std::format("{} - {}\n", C.m_FullName, H);
                    }
                    return Out;
                }
                // the whole name ("bench\PartsMistakes", "CreateAsset"), or the bare name of a command of any open editor
                for (auto& C : All)
                {
                    const auto Slash = C.m_FullName.rfind('\\');
                    const std::string_view Bare = Slash == std::string::npos ? std::string_view(C.m_FullName) : std::string_view(C.m_FullName).substr(Slash + 1);
                    if (C.m_FullName != Asked && Bare != Asked) continue;
                    Out += std::format("{}\n  {}\n", C.m_FullName, C.m_Help.empty() ? std::string("(this command has no description)") : C.m_Help);
                }
                if (!Out.empty()) return Out;
                // not found: the names that hold the word, so that a wrong spelling leads somewhere
                std::string Lower(Asked); for (auto& c : Lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                for (auto& C : All)
                {
                    std::string L = C.m_FullName; for (auto& c : L) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (L.find(Lower) != std::string::npos) Out += "  " + C.m_FullName + "\n";
                }
                return std::format("There is no command '{}'.{}", Asked, Out.empty() ? std::string(" 'help' lists every command.\n") : " Did you mean:\n" + Out);
            }
            return pHost->dispatch(Cmd);
        }



        if (Cmd == "help" || Cmd == "Help" || Cmd == "?")



        {



            for (auto& C : Routable)



                Out += (C.m_Help.empty() ? C.m_FullName : std::format("{} - {}", C.m_FullName, C.m_Help)) + "\n";



        }



        else if (Cmd.size() > 2 && Cmd.substr(Cmd.size() - 2) == "-h")



        {



            // Bypasses Route() here on purpose: the underlying command's own "-h" handling



            // (xundo::system::Execute/Query -> xcmdline::parser::printHelp()) writes straight to



            // std::cout - nothing this GUI process's console window or a pipe client ever sees - so



            // look the help text up directly instead of dispatching.



            std::string_view FullName = Cmd.substr(0, Cmd.find(' '));



            Out = History.GetCommandHelpFor(FullName) + "\n";



        }



        else



        {



            // Route()'s empty-string return is ambiguous on purpose for Edit commands ("ran fine,



            // nothing worth reporting" - xundo::system::Execute's own convention) - matches LevelEditor's



            // own set_property_cmd/etc, which all return {} on success. Only Query commands (none



            // registered for LevelEditor yet) get an explicit "(empty result)" placeholder, same as E27.



            std::string Result = History.Route(Cmd);



            if (!Result.empty())



                Out = Result + "\n";



            else if (Cmd.find("/Query/") != std::string_view::npos)



                Out = "(empty result)\n";



        }



        return Out;



    }







    //------------------------------------------------------------------------------------------------



    // Named-pipe server for xeditorcli - connect to \\.\pipe\xEditor_Console, write one



    // command line, read back the response, disconnect. Runs on its own detached background thread



    // for the app's whole lifetime - a local dev/debug feature, not something that needs a graceful



    // shutdown path (ConnectNamedPipe blocks indefinitely with no cancellation plumbing here, same as



    // E27's own reasoning - not worth building one for this).



    //------------------------------------------------------------------------------------------------



    struct command_console_pipe_bridge



    {



        std::mutex              m_Mutex;



        std::condition_variable m_Cond;



        bool                    m_bHasRequest  = false; // pipe thread -> main thread: a command is waiting



        bool                    m_bHasResponse = false; // main thread -> pipe thread: the answer is ready



        std::string             m_Request;



        std::string             m_Response;



    };







#if defined(_WIN32)
    // Reads one command from a connected pipe: the text up to the first line break that is NOT inside quotes (a quoted value may hold line breaks, so a client sends the whole
    // command and the line break that ends it). A command that ends inside a quote and sends no more for two seconds is handed over as it is (the parser says what is wrong
    // with it) instead of keeping the client waiting; one that grows past 4 MB is cut there. The command console pipe below reads through this.
    inline std::string ReadRequest(HANDLE hPipe) noexcept
    {
        constexpr std::size_t kMaxRequest = 4u << 20;
        std::string Request;
        char        Buf[4096];
        DWORD       BytesRead = 0;
        while (Request.size() < kMaxRequest && ReadFile(hPipe, Buf, sizeof(Buf), &BytesRead, nullptr) && BytesRead > 0)
        {
            Request.append(Buf, BytesRead);
            if (Request.find('\n') == std::string::npos) continue;
            bool bOpen = false;
            xcmdline::parser::Tokenize(Request, &bOpen);
            if (!bOpen) break;
            bool bMore = false;
            for (int Wait = 0; Wait < 40 && !bMore; ++Wait)
            {
                DWORD Avail = 0;
                bMore = PeekNamedPipe(hPipe, nullptr, 0, nullptr, &Avail, nullptr) && Avail > 0;
                if (!bMore) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (!bMore) break;
        }
        return Request;
    }

    inline void CommandConsolePipeThreadMain(command_console_pipe_bridge& Bridge) noexcept



    {
        // The pipe's name: \\.\pipe\xEditor_Console, or XEDITOR_PIPE's (xeditorcli and the smoke harness read the same variable)
        const std::string PipeName = [] { char Env[256]; const DWORD n = GetEnvironmentVariableA("XEDITOR_PIPE", Env, sizeof(Env)); return std::string(n > 0 && n < sizeof(Env) ? Env : "\\\\.\\pipe\\xEditor_Console"); }();



        for (;;)



        {



            HANDLE hPipe = CreateNamedPipeA(



                PipeName.c_str(),       // (XEDITOR_PIPE: a pipe of its own - an AI's or a test's editor beside a person's)



                PIPE_ACCESS_DUPLEX,



                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,



                1,      // one client at a time - xeditorcli is a one-shot connect/send/read/exit tool



                65536, 65536,



                0, nullptr);



            if (hPipe == INVALID_HANDLE_VALUE)



            {



                // (a busy name - another editor on the same XEDITOR_PIPE - was a silent hang: say why, once per new error)
                static DWORD LastError = 0;
                if (const DWORD Err = GetLastError(); Err != LastError) { LastError = Err; std::printf("[Console] CreateNamedPipe %s failed: error %lu%s\n", PipeName.c_str(), Err, Err == ERROR_ACCESS_DENIED || Err == ERROR_PIPE_BUSY ? " (the name is in use: another editor on this pipe?)" : ""); std::fflush(stdout); }
                std::this_thread::sleep_for(std::chrono::seconds(1));



                continue;



            }







            const BOOL bConnected = ConnectNamedPipe(hPipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);



            if (bConnected)



            {



                std::string Request = ReadRequest(hPipe);        // up to the first line break outside quotes



                while (!Request.empty() && (Request.back() == '\n' || Request.back() == '\r')) Request.pop_back();







                std::string Response;



                if (!Request.empty())



                {



                    std::unique_lock<std::mutex> Lock(Bridge.m_Mutex);



                    Bridge.m_Request      = Request;



                    Bridge.m_bHasRequest  = true;



                    Bridge.m_bHasResponse = false;



                    Bridge.m_Cond.notify_all();



                    Bridge.m_Cond.wait(Lock, [&] { return Bridge.m_bHasResponse; });



                    Response = Bridge.m_Response;



                }







                DWORD BytesWritten = 0;



                WriteFile(hPipe, Response.data(), static_cast<DWORD>(Response.size()), &BytesWritten, nullptr);



                FlushFileBuffers(hPipe);



            }



            DisconnectNamedPipe(hPipe);



            CloseHandle(hPipe);



        }



    }







#else

    //------------------------------------------------------------------------------------------------
    // Linux port: the same server over a Unix domain socket (source/Platform/xlion_console_socket_posix.h).
    // Same framing as the pipe: one command per connection, up to the first line break outside quotes;
    // the reply is written and the connection closed.
    //------------------------------------------------------------------------------------------------
    inline std::string ReadRequest(int Fd) noexcept
    {
        constexpr std::size_t kMaxRequest = 4u << 20;
        std::string Request;
        char        Buf[4096];
        for (;;)
        {
            if (Request.size() >= kMaxRequest) break;
            const auto n = xlion::console_socket::ReadSome(Fd, Buf, sizeof(Buf));
            if (n <= 0) break;
            Request.append(Buf, static_cast<std::size_t>(n));
            if (Request.find('\n') == std::string::npos) continue;
            bool bOpen = false;
            xcmdline::parser::Tokenize(Request, &bOpen);
            if (!bOpen) break;
            if (!xlion::console_socket::HasData(Fd, 2000)) break;     // ends inside a quote and nothing more came
        }
        return Request;
    }

    inline void CommandConsolePipeThreadMain(command_console_pipe_bridge& Bridge) noexcept
    {
        const std::string Path = xlion::console_socket::Path();
        int ListenFd = -1;
        for (;;)
        {
            if (ListenFd < 0)
            {
                ListenFd = xlion::console_socket::Listen(Path);
                if (ListenFd < 0) { std::this_thread::sleep_for(std::chrono::seconds(1)); continue; }
            }

            const int Fd = ::accept(ListenFd, nullptr, nullptr);
            if (Fd < 0) { if (errno != EINTR) { ::close(ListenFd); ListenFd = -1; } continue; }

            std::string Request = ReadRequest(Fd);
            while (!Request.empty() && (Request.back() == '\n' || Request.back() == '\r')) Request.pop_back();

            std::string Response;
            if (!Request.empty())
            {
                std::unique_lock<std::mutex> Lock(Bridge.m_Mutex);
                Bridge.m_Request      = Request;
                Bridge.m_bHasRequest  = true;
                Bridge.m_bHasResponse = false;
                Bridge.m_Cond.notify_all();
                Bridge.m_Cond.wait(Lock, [&] { return Bridge.m_bHasResponse; });
                Response = Bridge.m_Response;
            }
            xlion::console_socket::WriteAll(Fd, Response.data(), Response.size());
            ::shutdown(Fd, SHUT_RDWR);
            ::close(Fd);
        }
    }
#endif

    // Called once per frame from the main loop (LevelEditor_Main.cpp), grouped with



    // PollGameReload BEFORE BeginRendering - not after, unlike E27's own placement (which runs its



    // pump after BeginRendering): LevelEditor's own established convention (PollGameReload's own comment)



    // found that heavy state mutation nested inside an active ImGui frame corrupts its window-stack



    // bookkeeping, and a pipe-driven command can be just as heavy as a button click (e.g.



    // DeleteEntity's subtree walk) - so this follows PollGameReload's placement, not E27's.



    //



    // Appends into LogEntries (owned by the caller, not a local static) so a pipe-driven command is



    // visible in whatever future UI reads the same vector, exactly like one typed there - never a



    // silent side-channel. Tagged xeditor::log_source::Pipe (not User) for the same reason E27 does -



    // an AI-facing distinction worth keeping even before phase 6 gives it a color.



    inline void PumpCommandConsolePipe(command_console_pipe_bridge& Bridge, xundo::history& History, std::vector<xeditor::log_entry>& LogEntries) noexcept



    {



        std::unique_lock<std::mutex> Lock(Bridge.m_Mutex, std::try_to_lock);



        if (!Lock.owns_lock() || !Bridge.m_bHasRequest || Bridge.m_bHasResponse)



            return;







        const std::string Cmd = Bridge.m_Request;



        Lock.unlock();







        const auto Routable = History.GetRoutableCommands();



        const std::string Result = ProcessConsoleCommand(Cmd, History, Routable, xeditor::host::current());







        xeditor::RecordCommand(Cmd, xeditor::log_source::Pipe);
        LogEntries.push_back({ Cmd, xeditor::log_source::Pipe });



        if (!Result.empty())



            LogEntries.push_back({ Result, xeditor::log_source::System });







        Lock.lock();



        Bridge.m_Response     = Result;



        Bridge.m_bHasResponse = true;



        Bridge.m_bHasRequest  = false;



        Lock.unlock();



        Bridge.m_Cond.notify_all();



    }



}







#endif // LevelEditor_COMMAND_CONSOLE_PIPE_H



