#ifndef XEDITOR_DOCUMENT_EDITOR_H
#define XEDITOR_DOCUMENT_EDITOR_H
#pragma once

// What every "one resource, one window" editor shares, whatever the resource's file holds (a descriptor's properties, a node graph, ...):
// the document (identity, the paths of the descriptor, the compiled resource and the compiler's log, dirty flag, whole-file snapshots that
// undo uses), the Save / Compile / Undo / Redo commands, the compile feedback, and the window (toolbar, a dock space of panels isolated from
// every other editor). A resource type derives from document_editor with its own document type, adds panels and commands.
#include "source/Tools/Editor/xeditor_resource_editor.h"
#include "source/Tools/Editor/xeditor_inspector.h"
#include "source/Tools/Editor/xeditor_toolbar.h"
#include "source/Tools/Editor/xeditor_document_actions.h"
#include "source/Tools/Editor/xeditor_resource_tab.h"
#include "dependencies/xeditor/include/xeditor/full_editor_shell.h"
#include "dependencies/xeditor/include/xeditor/commands.h"
#include "dependencies/xeditor/include/xeditor/serialize.h"
#include "dependencies/xstrtool/source/xstrtool.h"
#include "source/Tools/Editor/xeditor_compile_logs.h"
#include "source/Tools/xgpu_imgui_breach.h"

#include <atomic>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <format>
#include <mutex>
#include <sstream>

namespace xeditor
{
    //--------------------------------------------------------------------------------------------
    // Document: a resource whose source is one file (Descriptor.txt)
    //--------------------------------------------------------------------------------------------
    struct file_document : IDocument
    {
        xresource::full_guid    m_Guid          = {};
        xresource_editor::library::guid      m_LibraryGuid   = {};
        std::wstring            m_DescriptorPath;       // <resource>.desc\Descriptor.txt
        std::wstring            m_ResourcePath;         // the compiled resource (may not exist yet)
        std::wstring            m_LogPath;              // the compiler's log folder (Details.txt, shader.txt, ... live there)
        std::wstring            m_TempDir;              // <project>\Cache\Temp: snapshots go here, inside the project, because reading some descriptors depends on where the file is
        bool                    m_bDirty        = false;
        std::function<void()>   m_OnReplaced;           // the content was rebuilt (an undo): rebind whatever points at it

        // What a resource type provides
        virtual bool    isLoaded()                                              const noexcept = 0;
        virtual bool    Reset()                                                       noexcept = 0;     // empty content of the right type (false: no such resource type)
        virtual bool    ReplaceFromFile(const std::wstring& Path)                     noexcept = 0;     // read the content again; the old one stays when reading fails
        virtual bool    WriteToFile(const std::wstring& Path)                         noexcept = 0;
        virtual void    Validate(std::vector<std::string>&)                     const noexcept {}

        xresource::full_guid getGuid() const noexcept override { return m_Guid; }
        std::string getDisplayName() const noexcept override { return ResolveResourceDisplayName(m_LibraryGuid, m_Guid, "<resource>"); }
        bool        isDirty() const noexcept override { return m_bDirty; }

        bool Load() noexcept override
        {
            std::wstring InfoPath;
            xresource_editor::g_LibMgr.getNodeInfo(m_LibraryGuid, m_Guid, [&](xresource_editor::library_db::info_node& Node) { InfoPath = Node.m_Path; });
            if (InfoPath.empty()) return false;
            GeneratePaths(InfoPath);

            if (!Reset()) return false;
            // A resource that was just created has no file yet: it starts empty.
            if (std::filesystem::exists(m_DescriptorPath) && !ReplaceFromFile(m_DescriptorPath)) return false;
            m_bDirty = false;
            return true;
        }

        std::string Save() noexcept override
        {
            if (!isLoaded()) return "nothing loaded";
            if (!WriteToFile(m_DescriptorPath)) return "could not write " + xstrtool::To(m_DescriptorPath);
            xresource_editor::g_LibMgr.MakeDescriptorDirty({ m_LibraryGuid.m_Instance }, m_Guid);     // this is what queues the compile
            m_bDirty = false;
            return {};
        }

        // The whole content as its own file text: the "before" state of any command that cannot say how to invert itself.
        std::string Snapshot() noexcept
        {
            if (!isLoaded()) return {};
            const std::wstring Tmp = SnapshotPath();
            if (!WriteToFile(Tmp)) return {};
            std::ifstream In(std::filesystem::path(Tmp), std::ios::binary);
            std::stringstream Text; Text << In.rdbuf();
            In.close();
            std::error_code Ec;                         // the project's file watcher may have it open: the file is left for the next snapshot to overwrite
            std::filesystem::remove(Tmp, Ec);
            return Text.str();
        }

        // Puts a snapshot's state back. m_OnReplaced tells the editor to rebind.
        bool Restore(const std::string& Text) noexcept
        {
            if (Text.empty()) return false;
            const std::wstring Tmp = SnapshotPath();
            { std::ofstream Out(std::filesystem::path(Tmp), std::ios::binary | std::ios::trunc); Out << Text; }
            const bool bOk = ReplaceFromFile(Tmp);
            std::error_code Ec;
            std::filesystem::remove(Tmp, Ec);
            if (!bOk) return false;
            m_bDirty = true;
            if (m_OnReplaced) m_OnReplaced();
            return true;
        }

    private:
        std::wstring SnapshotPath() const noexcept
        {
            std::filesystem::path Dir = m_TempDir.empty() ? std::filesystem::temp_directory_path() : std::filesystem::path(m_TempDir);
            std::error_code Ec;
            std::filesystem::create_directories(Dir, Ec);
            std::filesystem::path File = Dir / std::format(L"xeditor_snapshot_{:016X}.txt", m_Guid.m_Instance.m_Value);
            std::filesystem::remove(File, Ec);                              // a leftover another process holds open (the file watcher) cannot be written: writing it aborts, so that run uses a name of its own
            if (Ec) File += L".alt";
            return File.wstring();
        }

        // Descriptors\<Type>\xx\yy\<guid>.desc\info.txt  ->  the descriptor, the compiled resource and the log folder. A resource under
        // <project>\Cache\Descriptors keeps everything below <project>\Cache.
        void GeneratePaths(const std::wstring& InfoPath) noexcept
        {
            m_DescriptorPath = InfoPath;
            for (size_t i = 0; i + 8 <= m_DescriptorPath.size(); ++i)
            {
                bool bEq = true;
                for (size_t j = 0; j < 8 && bEq; ++j) bEq = towlower(m_DescriptorPath[i + j]) == L"info.txt"[j];
                if (bEq) { m_DescriptorPath.replace(i, 8, L"Descriptor.txt"); break; }
            }

            m_ResourcePath.clear();
            m_LogPath.clear();
            m_TempDir.clear();
            const auto Slash = m_DescriptorPath.rfind(L'\\');
            if (Slash == std::wstring::npos) return;
            const std::wstring Base = m_DescriptorPath.substr(0, Slash - sizeof("desc"));          // drops ".desc"
            const auto Pos = Base.rfind(L"Descriptors");
            if (Pos == std::wstring::npos) return;

            const bool bInCache = Pos >= 7 && Base.compare(Pos - 7, 7, L"\\Cache\\") == 0;
            const std::wstring Root = bInCache ? L"" : L"Cache\\";
            m_ResourcePath = Base;  m_ResourcePath.replace(Pos, sizeof("Descriptors"), Root + L"Resources\\Platforms\\WINDOWS\\");
            m_LogPath      = Base;  m_LogPath.replace(Pos, sizeof("Descriptors"), Root + L"Resources\\Logs\\");
            m_LogPath += L".log";

            std::wstring Project = Base.substr(0, Pos);                                             // ends with a backslash
            if (bInCache) Project.resize(Project.size() - sizeof("Cache"));                         // drops "Cache\"
            m_TempDir = Project + L"Cache\\Temp";
        }
    };

    //--------------------------------------------------------------------------------------------
    // Property text helpers shared by the commands that set a reflected property from text
    //--------------------------------------------------------------------------------------------
    namespace cmd_util
    {
        inline bool GetArg(const xcmdline::parser& Parser, xcmdline::parser::handle H, std::string& Out) noexcept
        {
            if (H.m_Value < 0 || !Parser.hasOption(H)) return false;
            auto Arg = Parser.getOptionArgAs<std::string>(H, 0);
            if (std::holds_alternative<xerr>(Arg)) return false;
            Out = std::get<std::string>(Arg);
            return true;
        }

        // The atomic types xproperty can turn into text and back (AnyToString/StringToAny assert on anything else).
        inline bool IsAtomicType(std::uint32_t Guid) noexcept
        {
            return [&]<typename...T>(std::tuple<T...>*) { return ((Guid == xproperty::settings::var_type<T>::guid_v) || ...); }
                (static_cast<xproperty::settings::atomic_types_tuple*>(nullptr));
        }

        inline std::string FormatValue(const xproperty::any& Value) noexcept
        {
            if (Value.isEnum())
            {
                // An enum is written and read as the name of the item; the any alone can fail to find the name (an enum with no table of its own): then its number
                const char* pName = Value.getEnumString();
                return pName ? std::string(pName) : std::to_string(Value.getEnumValue());
            }
            if (Value.is<std::string>())  return Value.get<std::string>();
            if (Value.is<std::wstring>()) return xstrtool::To(Value.get<std::wstring>());
            std::array<char, 256> Buffer{};
            const int Len = xproperty::settings::AnyToString(Buffer, Value);
            return std::string(Buffer.data(), Len > 0 ? static_cast<std::size_t>(Len) : 0);
        }

        // Text -> value of the given atomic type. False when the text does not parse. StringToAny is not used for the numbers: it is
        // noexcept and calls std::stoi and friends, so garbage text ends the process instead of being refused.
        inline bool ParseValue(xproperty::any& Out, std::uint32_t TypeGuid, std::string Text) noexcept
        {
            using namespace xproperty::settings;
            auto Number = [&]<typename T>(std::type_identity<T>) -> bool
            {
                T Value{};
                // an integer may be written in hex as #1F or 0x1F (guids: what descriptor files and ShowGraph show)
                auto Result = std::from_chars_result{ Text.data(), std::errc::invalid_argument };
                if constexpr (std::is_integral_v<T>)
                {
                    const int Skip = Text.starts_with('#') ? 1 : (Text.starts_with("0x") || Text.starts_with("0X")) ? 2 : 0;
                    Result = std::from_chars(Text.data() + Skip, Text.data() + Text.size(), Value, Skip ? 16 : 10);
                }
                else Result = std::from_chars(Text.data(), Text.data() + Text.size(), Value);
                if (Result.ec != std::errc() || Result.ptr != Text.data() + Text.size()) return false;
                Out.set<T>(Value);
                return true;
            };

            if (TypeGuid == var_type<std::int32_t>::guid_v)  return Number(std::type_identity<std::int32_t>{});
            if (TypeGuid == var_type<std::uint32_t>::guid_v) return Number(std::type_identity<std::uint32_t>{});
            if (TypeGuid == var_type<std::int16_t>::guid_v)  return Number(std::type_identity<std::int16_t>{});
            if (TypeGuid == var_type<std::uint16_t>::guid_v) return Number(std::type_identity<std::uint16_t>{});
            if (TypeGuid == var_type<std::int8_t>::guid_v)   return Number(std::type_identity<std::int8_t>{});
            if (TypeGuid == var_type<std::uint8_t>::guid_v)  return Number(std::type_identity<std::uint8_t>{});
            if (TypeGuid == var_type<std::int64_t>::guid_v)  return Number(std::type_identity<std::int64_t>{});
            if (TypeGuid == var_type<std::uint64_t>::guid_v) return Number(std::type_identity<std::uint64_t>{});
            if (TypeGuid == var_type<float>::guid_v)         return Number(std::type_identity<float>{});
            if (TypeGuid == var_type<double>::guid_v)        return Number(std::type_identity<double>{});
            if (TypeGuid == var_type<bool>::guid_v)
            {
                if (Text != "true" && Text != "false" && Text != "1" && Text != "0") return false;
                Out.set<bool>(Text == "true" || Text == "1");
                return true;
            }
            if (TypeGuid == var_type<std::string>::guid_v)   { Out.set<std::string>(Text);                  return true; }
            if (TypeGuid == var_type<std::wstring>::guid_v)  { Out.set<std::wstring>(xstrtool::To(Text));   return true; }
            if (TypeGuid == var_type<xresource::full_guid>::guid_v)
            {
                // "<instance hex>, <type hex>", exactly what AnyToString writes (StringToAny would take garbage for an empty guid)
                const auto Comma = Text.find(',');
                if (Comma == std::string::npos) return false;
                auto Hex = [](std::string_view Part, std::uint64_t& Value) noexcept
                {
                    while (!Part.empty() && Part.front() == ' ') Part.remove_prefix(1);
                    while (!Part.empty() && Part.back()  == ' ') Part.remove_suffix(1);
                    const auto Result = std::from_chars(Part.data(), Part.data() + Part.size(), Value, 16);
                    return !Part.empty() && Result.ec == std::errc() && Result.ptr == Part.data() + Part.size();
                };
                std::uint64_t Instance = 0, Type = 0;
                if (!Hex(std::string_view(Text).substr(0, Comma), Instance) || !Hex(std::string_view(Text).substr(Comma + 1), Type)) return false;
                Out.set<xresource::full_guid>(xresource::full_guid{ { Instance }, { Type } });
                return true;
            }
            // Anything else is an enum, which xproperty takes as the name of the item; a property of another kind refuses it when it is set
            Out.set<std::string>(Text);
            return true;
        }

        // A reflected object and where it lives
        struct property_target
        {
            const xproperty::type::object*  m_pObject   = nullptr;
            void*                           m_pInstance = nullptr;
        };

        inline bool FindProperty(const property_target& Target, const std::string& Path, xproperty::any& Out) noexcept
        {
            bool bFound = false;
            xproperty::settings::context Context;
            xproperty::sprop::collector(Target.m_pInstance, *Target.m_pObject, Context, [&](const char* pName, xproperty::any&& Data, const xproperty::type::members&, bool, const void*) noexcept
            {
                if (!bFound && Path == pName) { Out = std::move(Data); bFound = true; }
            });
            return bFound;
        }

        // "path = value" for every atomic property of the object whose path contains Filter, one per line.
        inline std::string ListProperties(const property_target& Target, const std::string& Filter) noexcept
        {
            std::string Out;
            xproperty::settings::context Context;
            xproperty::sprop::collector(Target.m_pInstance, *Target.m_pObject, Context, [&](const char* pName, xproperty::any&& Data, const xproperty::type::members& Member, bool, const void*) noexcept
            {
                if (!Data.m_pType || !(IsAtomicType(Data.getTypeGuid()) || Data.isEnum()) || std::string_view(pName).find(Filter) == std::string_view::npos) return;
                if (std::holds_alternative<xproperty::type::members::scope>(Member.m_Variant) || std::holds_alternative<xproperty::type::members::props>(Member.m_Variant)) return;
                Out += std::format("{} = {}\n", pName, FormatValue(Data));
            });
            return Out.empty() ? "(no properties)" : Out;
        }

        inline bool SetValue(const property_target& Target, const std::string& Path, std::uint32_t TypeGuid, const std::string& Text) noexcept
        {
            xproperty::any Value;
            if (!ParseValue(Value, TypeGuid, Text)) return false;
            // An enum item name that does not exist is ignored by xproperty without an error: a value that neither changed nor is the one asked for
            const bool bEnum = !IsAtomicType(TypeGuid);
            xproperty::any Before;
            if (bEnum && !FindProperty(Target, Path, Before)) return false;

            std::string Error;
            xproperty::settings::context Context;
            xproperty::sprop::setProperty(Error, Target.m_pInstance, *Target.m_pObject, xproperty::sprop::container::prop{ Path, Value }, Context);
            if (!Error.empty()) return false;
            if (!bEnum) return true;

            xproperty::any After;
            if (!FindProperty(Target, Path, After)) return false;
            const std::string Now = FormatValue(After);
            return Now == Text || Now != FormatValue(Before);
        }
    }

    //--------------------------------------------------------------------------------------------
    // Commands every document editor has: queries (xundo keeps them apart from edits, and none is itself undoable)
    //--------------------------------------------------------------------------------------------
    // The state of the last compile of a resource, its validation errors and the tail of the compiler's log: what CompileStatus answers
    inline std::string DescribeCompile(const std::shared_ptr<xresource_editor::compilation::historical_entry::log>& Log, bool bDirty, const std::vector<std::string>& Errors, int nLines, bool bOrderOpen = false) noexcept
    {
        using result = xresource_editor::compilation::historical_entry::result;
        std::string Text;
        std::string Tail;
        result Result = result::SUCCESS;
        if (Log)
        {
            xcontainer::lock::scope Lock(*Log);
            Result = Log->get().m_Result;
            const std::string& Full = Log->get().m_Log;
            std::size_t Start = Full.size();
            for (int i = 0; i < nLines && Start > 0; ++i)
            {
                const auto Newline = Full.rfind('\n', Start > 1 ? Start - 2 : 0);
                Start = Newline == std::string::npos ? 0 : Newline + 1;
            }
            Tail = Full.substr(Start);
        }
        const char* pState = "success";
        switch (Result)
        {
        case result::QUEUED:             pState = "queued";                 break;
        case result::COMPILING:          pState = "compiling";              break;
        case result::COMPILING_WARNINGS: pState = "compiling (warnings)";   break;
        case result::SUCCESS:            pState = "success";                break;
        case result::SUCCESS_WARNINGS:   pState = "success (warnings)";     break;
        case result::FAILURE:            pState = "failed";                 break;
        case result::CANCELLED:          pState = "cancelled";              break;
        }
        // The compile of the resource is over but its order is not: what it made (a font's atlas) still compiles. Not done, whatever its own log says.
        if (bOrderOpen && (Result == result::SUCCESS || Result == result::SUCCESS_WARNINGS || Result == result::FAILURE)) pState = "compiling (what it made is not done)";
        Text = std::format("state: {}\nunsaved changes: {}\nvalidation errors: {}\n", pState, bDirty ? "yes" : "no", Errors.size());
        for (auto& E : Errors) Text += "  " + E + "\n";
        if (!Tail.empty()) Text += "log (last lines):\n" + Tail;
        return Text;
    }

    namespace document_cmds
    {
        struct compile_status_cmd : xundo::query_command_base
        {
            file_document&                                              m_Doc;
            std::shared_ptr<xresource_editor::compilation::historical_entry::log>&   m_Log;
            std::vector<std::string>&                                   m_Errors;
            compile_status_cmd(xundo::system& System, file_document& Doc, std::shared_ptr<xresource_editor::compilation::historical_entry::log>& Log, std::vector<std::string>& Errors) noexcept
                : query_command_base(System, "CompileStatus", nullptr), m_Doc(Doc), m_Log(Log), m_Errors(Errors) { RegisterArguments(); }
            const char* getCommandHelp() const noexcept override { return "How the last compile of the resource went: state (compiling, success, failed), unsaved changes, validation errors, the compiler's log. Usage: CompileStatus [-Lines n]"; }
            void RegisterArguments() noexcept override { m_hLines = m_Parser.addOption("Lines", "How many lines of the log (default 15)", false, 1); }
            std::string Query() noexcept override
            {
                std::string Lines;
                int n = 15;
                if (cmd_util::GetArg(m_Parser, m_hLines, Lines) && std::from_chars(Lines.data(), Lines.data() + Lines.size(), n).ec != std::errc()) return "CompileStatus: Lines takes a number";
                std::vector<std::string> Errors = m_Errors;
                if (auto Open = xresource_editor::g_LibMgr.FindOpenOrder(m_Doc.m_Guid)) m_Log = std::move(Open);       // (nothing renders in a headless editor)
                if (Errors.empty() && m_Doc.isLoaded()) m_Doc.Validate(Errors);
                return DescribeCompile(m_Log, m_Doc.isDirty(), Errors, n, xresource_editor::g_LibMgr.FindOpenOrder(m_Doc.m_Guid) != nullptr);
            }
            xcmdline::parser::handle m_hLines;
        };

        struct save_cmd : xundo::query_command_base
        {
            file_document& m_Doc;
            std::function<std::string()> m_Note;      // the editor's own word about what was saved (a model the checks refuse), empty when there is none
            save_cmd(xundo::system& System, file_document& Doc) noexcept : query_command_base(System, "Save", nullptr), m_Doc(Doc) {}
            const char* getCommandHelp() const noexcept override { return "Saves the resource's file (which queues its compile). Usage: Save"; }
            void RegisterArguments() noexcept override {}
            std::string Query() noexcept override
            {
                auto Err = m_Doc.Save();
                if (!Err.empty()) return "Save: " + Err;
                std::vector<std::string> Errors;            // (saved, but a compile of it will fail: say so here, not only in CompileStatus)
                if (m_Doc.isLoaded()) m_Doc.Validate(Errors);
                if (Errors.empty()) { const std::string Note = m_Note ? m_Note() : std::string{}; return Note.empty() ? std::string("Save: saved") : "Save: saved. " + Note; }
                return Errors.empty() ? "Save: saved" : std::format("Save: saved, but it will NOT compile ({} validation error{}; the last good compile stays): {}", Errors.size(), Errors.size() == 1 ? "" : "s", Errors.front());
            }
        };

        struct compile_cmd : xundo::query_command_base
        {
            file_document&            m_Doc;
            std::vector<std::string>& m_Errors;
            std::shared_ptr<xresource_editor::compilation::historical_entry::log>* m_pLog;     // the editor's (when it keeps one): it holds the order from the moment it is made
            compile_cmd(xundo::system& System, file_document& Doc, std::vector<std::string>& Errors, std::shared_ptr<xresource_editor::compilation::historical_entry::log>* pLog = nullptr) noexcept
                : query_command_base(System, "Compile", nullptr), m_Doc(Doc), m_Errors(Errors), m_pLog(pLog) {}
            const char* getCommandHelp() const noexcept override { return "Validates the resource, saves it and queues the compile. Usage: Compile"; }
            void RegisterArguments() noexcept override {}
            std::string Query() noexcept override
            {
                m_Errors.clear();
                if (!m_Doc.isLoaded()) return "Compile: nothing loaded";
                m_Doc.Validate(m_Errors);
                if (!m_Errors.empty())
                {
                    std::string Text = std::format("Compile: {} validation error(s)", m_Errors.size());
                    for (auto& E : m_Errors) Text += "\n  " + E;
                    return Text;
                }
                auto Err = m_Doc.Save();
                if (!Err.empty()) return "Compile: " + Err;
                // The order is made here, not when the file monitor sees the saved file: the editor (this one or one opened later) finds it right away
                auto Order = xresource_editor::g_LibMgr.RequestCompile({ m_Doc.m_LibraryGuid.m_Instance }, m_Doc.m_Guid);
                if (Order && m_pLog) *m_pLog = Order;
                return Order ? std::format("Compile: saved, compile queued (order {})", [&] { xcontainer::lock::scope Lk(*Order); return Order->get().m_Order; }()) : "Compile: saved, nothing to compile";
            }
        };

        // The Cancel button (what Compile becomes while a compile runs): the compiler's process tree ends, the result is "cancelled"
        struct cancel_compile_cmd : xundo::query_command_base
        {
            file_document&                                                          m_Doc;
            std::shared_ptr<xresource_editor::compilation::historical_entry::log>& m_Log;
            cancel_compile_cmd(xundo::system& System, file_document& Doc, std::shared_ptr<xresource_editor::compilation::historical_entry::log>& Log) noexcept : query_command_base(System, "CancelCompile", nullptr), m_Doc(Doc), m_Log(Log) {}
            const char* getCommandHelp() const noexcept override { return "Stops the compile that runs: the compiler and every process it started end, the resource is marked cancelled. Usage: CancelCompile"; }
            void RegisterArguments() noexcept override {}
            std::string Query() noexcept override
            {
                using result = xresource_editor::compilation::historical_entry::result;
                if (auto Open = xresource_editor::g_LibMgr.FindOpenOrder(m_Doc.m_Guid)) m_Log = std::move(Open);
                if (!m_Log) return "CancelCompile: no compile";
                std::uint64_t Order;
                {
                    xcontainer::lock::scope Lock(*m_Log);
                    Order = m_Log->get().m_Order;
                }
                // The manager finds the order, and everything of its tree that is not over: what waits leaves the queue, what runs has its compiler ended.
                // An order that is over finds nothing (even when its compile ended, what it made may still compile: that is cancelled too).
                return xresource_editor::g_LibMgr.CancelCompile(Order) ? "CancelCompile: cancelling" : "CancelCompile: no compile is running";
            }
        };

        // ShowPanel: brings one of the editor's panels to the front (its tab chosen) - the console's way to what a click on a tab does (R194: every
        // control has a command; the harness click on a tab is not reliable)
        struct show_panel_cmd : xundo::query_command_base
        {
            std::string&                m_Want;
            xcmdline::parser::handle    m_hName;
            show_panel_cmd(xundo::system& System, std::string& Want) noexcept : query_command_base(System, "ShowPanel", nullptr), m_Want(Want) { RegisterArguments(); }
            const char* getCommandHelp() const noexcept override { return "Brings a panel of this editor to the front (its tab chosen). Usage: ShowPanel -Name \"Bone Hierarchy\""; }
            void RegisterArguments() noexcept override { m_hName = m_Parser.addOption("Name", "The panel's name as its tab shows it", true, 1); }
            std::string Query() noexcept override
            {
                std::string Name; if (!cmd_util::GetArg(m_Parser, m_hName, Name) || Name.empty()) return "ShowPanel: give -Name";
                m_Want = Name; return "ShowPanel: " + Name;
            }
        };

        // EditMode: the editor's Edit Mode bar from the console (R197; the bar's buttons and this are one switch)
        struct edit_mode_cmd : xundo::query_command_base
        {
            std::function<std::string(const std::string&)> m_Fn;
            xcmdline::parser::handle                        m_hMode;
            edit_mode_cmd(xundo::system& System, std::function<std::string(const std::string&)> Fn) noexcept : query_command_base(System, "EditMode", nullptr), m_Fn(std::move(Fn)) { RegisterArguments(); }
            const char* getCommandHelp() const noexcept override { return "The editor's Edit Mode (the drop-down on its view's toolbar): what you edit decides what the view and the left panel show. Without -Mode: the current one and the list. Usage: EditMode [-Mode IK]"; }
            void RegisterArguments() noexcept override { m_hMode = m_Parser.addOption("Mode", "The mode's name as its button shows it", false, 1); }
            std::string Query() noexcept override { std::string M; (void)cmd_util::GetArg(m_Parser, m_hMode, M); return m_Fn(M); }
        };

        struct undo_cmd : xundo::query_command_base
        {
            undo_cmd(xundo::system& System) noexcept : query_command_base(System, "Undo", nullptr) { RegisterArguments(); }
            const char* getCommandHelp() const noexcept override { return "Undoes the last edit and names it. With -Edit it takes back exactly that edit (the number its receipt gave), and refuses when another edit came after it. Usage: Undo [-Edit number]"; }
            void RegisterArguments() noexcept override { m_hEdit = m_Parser.addOption("Edit", "The edit's number, from its receipt", false, 1); }
            xcmdline::parser::handle m_hEdit;
            // Names the step it took back, so that whoever asked (a person's key or an AI's line) knows which one it was
            std::string Query() noexcept override
            {
                const int i = m_System.GetUndoIndex();
                if (std::string E; cmd_util::GetArg(m_Parser, m_hEdit, E))
                {
                    const unsigned long Want = std::strtoul(E.c_str(), nullptr, 10), Last = m_System.GetLastEditId();
                    if (Want == 0) return std::format("rejected: nothing was taken back. -Edit '{}' is not an edit's number", E);
                    if (Want != Last)
                    {
                        for (int k = 0; k < i; ++k) if (m_System.GetHistoryEditId(static_cast<std::size_t>(k)) == Want)
                            return std::format("rejected: nothing was taken back. Edit {} is not the last one: edit {} came after it ({})", Want, Last, m_System.GetHistoryCommandString(static_cast<std::size_t>(i - 1)).substr(0, 120));
                        return std::format("rejected: nothing was taken back. There is no edit {} to take back{}", Want, Last ? std::format("; the last one is edit {}", Last) : std::string("; nothing is left to take back"));
                    }
                }
                if (i <= 0) return "Undo: nothing to take back";
                const std::string What = m_System.GetHistoryCommandString(static_cast<std::size_t>(i - 1));
                const auto Id = m_System.GetHistoryEditId(static_cast<std::size_t>(i - 1));
                m_System.Undo();
                // A step that could not be taken back says so, and is still the last edit
                if (const std::string Problem = m_System.TakeStepProblem(); !Problem.empty())
                    return std::format("Undo: {}, edit {} {}: {} ({})", m_System.StepIsInPart() ? "done in part" : "NOT done", Id, m_System.StepIsInPart() ? "is neither whole nor taken back" : "stays", Problem, What.substr(0, 120));
                const std::string Note = m_System.TakeReceipt();
                return m_System.GetUndoIndex() < i ? std::format("Undo: done, took back edit {}: {}{}", Id, What.substr(0, 200), Note.empty() ? std::string() : "\nnote: " + Note) : std::string("Undo: nothing was taken back");
            }
        };

        struct redo_cmd : xundo::query_command_base
        {
            redo_cmd(xundo::system& System) noexcept : query_command_base(System, "Redo", nullptr) {}
            const char* getCommandHelp() const noexcept override { return "Redoes the last undone edit. Usage: Redo"; }
            void RegisterArguments() noexcept override {}
            std::string Query() noexcept override
            {
                const int i = m_System.GetUndoIndex();
                if (i < 0 || static_cast<std::size_t>(i) >= m_System.GetHistoryCount()) return "Redo: nothing to do again";
                const std::string What = m_System.GetHistoryCommandString(static_cast<std::size_t>(i));
                m_System.Redo();
                if (const std::string Problem = m_System.TakeStepProblem(); !Problem.empty())
                    return std::format("Redo: {}, edit {} {}: {} ({})", m_System.StepIsInPart() ? "done in part" : "NOT done", m_System.GetHistoryEditId(static_cast<std::size_t>(i)), m_System.StepIsInPart() ? "is neither whole nor taken back" : "stays taken back", Problem, What.substr(0, 120));
                return m_System.GetUndoIndex() > i ? "Redo: done, did again: " + What.substr(0, 200) : std::string("Redo: nothing was done again");
            }
        };
    }

    // A query whose answer an editor computes itself, for the few that do not need a class of their own
    struct lambda_query_cmd : xundo::query_command_base
    {
        const char*                 m_pHelp;
        std::function<std::string()> m_Fn;
        lambda_query_cmd(xundo::system& System, const char* pName, const char* pHelp, std::function<std::string()> Fn) noexcept : query_command_base(System, pName, nullptr), m_pHelp(pHelp), m_Fn(std::move(Fn)) {}
        const char* getCommandHelp() const noexcept override { return m_pHelp; }
        void RegisterArguments() noexcept override {}
        std::string Query() noexcept override { return m_Fn(); }
    };

    //--------------------------------------------------------------------------------------------
    // Commands for the settings an editor's preview is drawn with (an inspector over a reflected settings struct). Those are view state, not part
    // of the resource, so they are queries: not undoable, and they never dirty the document. Path and value are text like SetProperty's.
    //--------------------------------------------------------------------------------------------
    template<class T_SETTINGS>
    struct set_preview_cmd : xundo::query_command_base
    {
        T_SETTINGS& m_Settings;

        set_preview_cmd(xundo::system& System, T_SETTINGS& Settings) noexcept : query_command_base(System, "SetPreview", nullptr), m_Settings(Settings) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override { return "Sets one preview setting. Usage: SetPreview -Path text -Value text (paths as ListPreview shows them)"; }
        void RegisterArguments() noexcept override
        {
            m_hPath  = m_Parser.addOption("Path",  "Setting path", true, 1);
            m_hValue = m_Parser.addOption("Value", "New value",    true, 1);
        }
        std::string Query() noexcept override
        {
            std::string Path, Value;
            if (!cmd_util::GetArg(m_Parser, m_hPath, Path) || !cmd_util::GetArg(m_Parser, m_hValue, Value)) return "SetPreview: bad arguments";

            const cmd_util::property_target Target{ xproperty::getObjectByType<T_SETTINGS>(), &m_Settings };
            xproperty::any Current;
            if (!cmd_util::FindProperty(Target, Path, Current)) return std::format("SetPreview: no setting '{}'", Path);
            if (!cmd_util::SetValue(Target, Path, Current.getTypeGuid(), Value)) return std::format("SetPreview: '{}' does not take '{}'", Path, Value);
            return "SetPreview: done";
        }
        xcmdline::parser::handle m_hPath, m_hValue;
    };

    template<class T_SETTINGS>
    struct list_preview_cmd : xundo::query_command_base
    {
        T_SETTINGS& m_Settings;

        list_preview_cmd(xundo::system& System, T_SETTINGS& Settings) noexcept : query_command_base(System, "ListPreview", nullptr), m_Settings(Settings) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override { return "Lists the preview settings (path = value), the paths SetPreview takes. Usage: ListPreview [-Filter text]"; }
        void RegisterArguments() noexcept override { m_hFilter = m_Parser.addOption("Filter", "Only paths containing this text", false, 1); }
        std::string Query() noexcept override
        {
            std::string Filter;
            cmd_util::GetArg(m_Parser, m_hFilter, Filter);
            return cmd_util::ListProperties({ xproperty::getObjectByType<T_SETTINGS>(), &m_Settings }, Filter);
        }
        xcmdline::parser::handle m_hFilter;
    };

    // The same for an editor whose preview has settings in more than one object
    using preview_targets = std::function<std::vector<cmd_util::property_target>()>;

    struct set_preview_multi_cmd : xundo::query_command_base
    {
        preview_targets m_Targets;
        set_preview_multi_cmd(xundo::system& System, preview_targets Targets) noexcept : query_command_base(System, "SetPreview", nullptr), m_Targets(std::move(Targets)) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override { return "Sets one preview setting. Usage: SetPreview -Path text -Value text (paths as ListPreview shows them)"; }
        void RegisterArguments() noexcept override
        {
            m_hPath  = m_Parser.addOption("Path",  "Setting path", true, 1);
            m_hValue = m_Parser.addOption("Value", "New value",    true, 1);
        }
        std::string Query() noexcept override
        {
            std::string Path, Value;
            if (!cmd_util::GetArg(m_Parser, m_hPath, Path) || !cmd_util::GetArg(m_Parser, m_hValue, Value)) return "SetPreview: bad arguments";
            for (auto& Target : m_Targets())
            {
                xproperty::any Current;
                if (!cmd_util::FindProperty(Target, Path, Current)) continue;
                if (!cmd_util::SetValue(Target, Path, Current.getTypeGuid(), Value)) return std::format("SetPreview: '{}' does not take '{}'", Path, Value);
                return "SetPreview: done";
            }
            return std::format("SetPreview: no setting '{}'", Path);
        }
        xcmdline::parser::handle m_hPath, m_hValue;
    };

    struct list_preview_multi_cmd : xundo::query_command_base
    {
        preview_targets m_Targets;
        list_preview_multi_cmd(xundo::system& System, preview_targets Targets) noexcept : query_command_base(System, "ListPreview", nullptr), m_Targets(std::move(Targets)) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override { return "Lists the preview settings (path = value), the paths SetPreview takes. Usage: ListPreview [-Filter text]"; }
        void RegisterArguments() noexcept override { m_hFilter = m_Parser.addOption("Filter", "Only paths containing this text", false, 1); }
        std::string Query() noexcept override
        {
            std::string Filter, Text;
            cmd_util::GetArg(m_Parser, m_hFilter, Filter);
            for (auto& Target : m_Targets())
            {
                auto Part = cmd_util::ListProperties(Target, Filter);
                if (Part != "(no properties)") Text += Part;
            }
            return Text.empty() ? "(no properties)" : Text;
        }
        xcmdline::parser::handle m_hFilter;
    };

    //--------------------------------------------------------------------------------------------
    // The editor window
    //--------------------------------------------------------------------------------------------
    template<class T_DOC>
    struct document_editor : resource_editor
    {
        // Where a panel docks: left column (a second panel there docks below the first), the middle (a second one docks below), right column,
        // or bottom_wide: a strip along the whole bottom, under the side columns too (a timeline).
        enum class dock { left, left_bottom, center, bottom, right, bottom_wide, right_bottom };

        // Bump in an editor when its default layout changes: the saved layout of the old version is not reused (the dock space is built again)
        virtual int LayoutVersion() const noexcept { return 0; }
        // The share of the middle column's height the bottom panels get when the layout is first built
        virtual float BottomShare() const noexcept { return 0.3f; }
        virtual float LeftDockRatio() const noexcept { return 0.25f; }     // the left column's share of the width (an editor whose main panel is on the left takes more)

        struct panel
        {
            std::string             m_Title;        // window title with the resource's id, unique per editor
            dock                    m_Where;
            std::function<void()>   m_Render;       // the window's content
            ImGuiWindowFlags        m_Flags = 0;
            std::function<bool()>   m_Shown;        // empty: always. Else asked every frame: false = this document has no use for the panel, and it is not there
        };

        T_DOC                                   m_Document;
        xundo::system                           m_Undo;
        std::vector<void*>                      m_ScopedInstances;          // what this editor gave the actions as an instance (forgotten at close)
        document_actions                        m_Actions{ *this };         // Save / Undo / Redo / Compile as actions: their keys, menu items and hints (see xeditor_document_actions.h)
        std::vector<std::string>                m_ValidationErrors;
        document_cmds::save_cmd                 m_Save;
        document_cmds::compile_cmd              m_Compile;
        document_cmds::undo_cmd                 m_UndoCmd;
        document_cmds::redo_cmd                 m_RedoCmd;
        document_cmds::compile_status_cmd       m_CompileStatus;
        document_cmds::cancel_compile_cmd       m_CancelCompile;
        std::string                             m_ShowPanel;                // ShowPanel's request: that panel comes to the front next frame
        document_cmds::show_panel_cmd           m_ShowPanelCmd{ m_Undo, m_ShowPanel };
        int                                     m_EditMode = 0;             // the Edit Mode bar's choice (index into EditModes)
        document_cmds::edit_mode_cmd            m_EditModeCmd{ m_Undo, [this](const std::string& M) { return EditModeCommand(M); } };

        xgpu::device*                           m_pDevice = nullptr;
        std::string                             m_TypeName;
        std::string                             m_IdSuffix;                 // "##<instance><type>"
        std::vector<panel>                      m_Panels;
        std::atomic<bool>                       m_bCompileStarted = false;  // a compile began: OnCompileStarted runs on the next frame
        bool                                    m_bCompiled = false;        // a compile finished OK: OnCompiled runs on the next frame
        bool                                    m_bCompileFailed = false;   // one failed: OnCompileFailed runs on the next frame
        mutable std::mutex                      m_CompileStartMutex;
        std::filesystem::file_time_type         m_CompileStart{};
        std::shared_ptr<xresource_editor::compilation::historical_entry::log> m_CompilationLog = std::make_shared<xresource_editor::compilation::historical_entry::log>(
            xresource_editor::compilation::historical_entry::communication{ .m_Result = xresource_editor::compilation::historical_entry::result::SUCCESS });

        document_editor(const char* pTypeName, xresource::full_guid Guid, xresource_editor::library::guid LibraryGuid, xgpu::device* pDevice) noexcept
            : m_Save(m_Undo, m_Document), m_Compile(m_Undo, m_Document, m_ValidationErrors, &m_CompilationLog), m_UndoCmd(m_Undo), m_RedoCmd(m_Undo), m_CompileStatus(m_Undo, m_Document, m_CompilationLog, m_ValidationErrors), m_CancelCompile(m_Undo, m_Document, m_CompilationLog)
            , m_pDevice(pDevice), m_TypeName(pTypeName)
        {
            m_Document.m_Guid        = Guid;
            m_Document.m_LibraryGuid = LibraryGuid;
            if (auto Err = m_Undo.Init({}, false); !Err.empty()) printf("%s editor undo Init: %s\n", pTypeName, Err.c_str());
            m_Document.Load();
            m_Document.m_OnReplaced = [this] { OnDocumentReplaced(); };

            m_IdSuffix = std::format("##{:016X}{:016X}", Guid.m_Instance.m_Value, Guid.m_Type.m_Value);
            xresource_editor::g_LibMgr.m_OnCompilationState.Register<&document_editor::OnCompilationState>(*this);
            xresource_editor::g_LibMgr.m_OnOrderDone.Register<&document_editor::OnOrderDone>(*this);
        }

        ~document_editor() noexcept override { if (auto* pCtx = ActionContext()) for (void* p : m_ScopedInstances) pCtx->Forget(p); xresource_editor::g_LibMgr.m_OnCompilationState.RemoveDelegates(this); xresource_editor::g_LibMgr.m_OnOrderDone.RemoveDelegates(this); }

        // ---- what a resource type overrides
        // An editor with actions of its own (a preview key, say) makes them live here: called for every window of the editor, after Editor/... is.
        virtual void RegisterActions(ximgui::actions::context&) noexcept {}

        // ImGui::Begin for one of this editor's windows: its actions are live while that window has the focus.
        bool BeginEditorWindow(const char* pTitle, bool* pOpen = nullptr, ImGuiWindowFlags Flags = 0) noexcept
        {
            const bool bShown = ImGui::Begin(pTitle, pOpen, Flags);
            if (auto* pCtx = ActionContext())
            {
                const std::size_t First = pCtx->ScopeCount();
                pCtx->Scope(m_Actions); RegisterActions(*pCtx);
                // which instances this editor gave (its own actions and a subclass's): they are forgotten when it closes
                for (std::size_t i = First; i < pCtx->ScopeCount(); ++i)
                    if (void* p = pCtx->ScopeInstance(i); std::find(m_ScopedInstances.begin(), m_ScopedInstances.end(), p) == m_ScopedInstances.end()) m_ScopedInstances.push_back(p);
            }
            return bShown;
        }

        // ---- Edit modes (R197): an editor with several things to edit (Bones, Constraints, IK) lists them; the bar under the toolbar picks one and the
        // mode - never a visible tab - decides what the view and the left (display/debug) panel show. EditModeCombo() goes on the editing view's toolbar.
        virtual std::span<const char* const> EditModes()     const noexcept { return {}; }
        virtual std::span<const char* const> EditModeHelp()  const noexcept { return {}; }
        virtual void OnEditMode(int /*From*/, int /*To*/) noexcept {}
        bool EditModeCombo(float Width = 0.0f) noexcept { int M = m_EditMode; if (!xeditor::EditModeCombo(EditModes(), EditModeHelp(), M, Width)) return false; SetEditMode(M); return true; }     // (put it on the editing view's toolbar)
        void SetEditMode(int Mode) noexcept { if (Mode == m_EditMode || Mode < 0 || Mode >= int(EditModes().size())) return; const int From = m_EditMode; m_EditMode = Mode; OnEditMode(From, Mode); }
        std::string EditModeCommand(const std::string& Want) noexcept
        {
            const auto M = EditModes();
            if (M.empty()) return "EditMode: this editor has no edit modes";
            std::string List; for (const auto* p : M) List += (List.empty() ? "" : ", ") + std::string(p);
            if (Want.empty()) return std::format("EditMode: {} (modes: {})", M[std::size_t(m_EditMode)], List);
            for (int i = 0; i < int(M.size()); ++i) if (xstrtool::findI(M[std::size_t(i)], Want) == 0 && std::string_view(M[std::size_t(i)]).size() == Want.size()) { SetEditMode(i); return std::format("EditMode: {}", M[std::size_t(i)]); }
            return std::format("EditMode: no mode '{}' (modes: {})", Want, List);
        }

        virtual void OnDocumentReplaced() noexcept {}           // an undo rebuilt the content
        virtual void OnCompileStarted()   noexcept {}           // a compile of this resource began: the compiled files are about to be replaced, let go of them
        virtual void OnCompiled()         noexcept {}           // a compile of this resource finished: reload what shows it
        virtual void OnCompileFailed()    noexcept {}           // a compile of this resource failed: the log says why
        // Windows an editor draws of its own inside its dock space, besides its fixed panels (the script module editor: one window per open source file). Called
        // after the panels, with the window class that keeps them docked to this editor only.
        virtual void RenderExtraWindows(const ImGuiWindowClass&) noexcept {}

        IDocument&     getDocument() noexcept override { return m_Document; }
        xundo::system& getUndo()     noexcept override { return m_Undo; }
        bool           isLoaded() const noexcept override { return m_Document.isLoaded(); }

        // A panel's title; the id suffix keeps two open editors' panels apart.
        // Shown: for a panel only some documents of the type have a use for (the model editor's Graph: models made from a parts file)
        void AddPanel(const char* pName, dock Where, std::function<void()> Render, ImGuiWindowFlags Flags = 0, std::function<bool()> Shown = {}) noexcept
        {
            m_Panels.push_back({ std::string(pName) + m_IdSuffix, Where, std::move(Render), Flags, std::move(Shown) });
        }

        void OnCompilationState(xresource_editor::library_mgr&, xresource_editor::library::guid, xresource::full_guid Compiling, std::shared_ptr<xresource_editor::compilation::historical_entry::log>& Log) noexcept
        {
            if (Compiling != m_Document.m_Guid) return;
            if (m_CompilationLog.get() != Log.get()) m_CompilationLog = Log;
            if (!m_CompilationLog) return;
            xresource_editor::compilation::historical_entry::result Result;
            std::uint64_t                                           Order;
            {
                xcontainer::lock::scope Lock(*m_CompilationLog);
                Result = m_CompilationLog->get().m_Result;
                Order  = m_CompilationLog->get().m_Order;
            }
            if (Result == xresource_editor::compilation::historical_entry::result::COMPILING || Result == xresource_editor::compilation::historical_entry::result::COMPILING_WARNINGS)
            {
                // Stamped here, on the compile thread, the moment the compile is seen: any compiled file older than this is stale. Stamping when the
                // main thread gets to the flag can be after a fast compile already wrote its files.
                SetCompileStartTime(std::filesystem::file_time_type::clock::now());
                m_bCompileStarted = true;
            }
            // The end of the compile of a resource that was queued by itself waits for what it made (OnOrderDone); what another compile made says so here
            else if (!xresource_editor::g_LibMgr.IsRootOrder(Order))
            {
                if (Result == xresource_editor::compilation::historical_entry::result::SUCCESS || Result == xresource_editor::compilation::historical_entry::result::SUCCESS_WARNINGS)
                    m_bCompiled = true;
                else if (Result == xresource_editor::compilation::historical_entry::result::FAILURE || Result == xresource_editor::compilation::historical_entry::result::CANCELLED)
                    m_bCompileFailed = true;
            }
        }

        // The order of this resource is over - it and everything its compile made (a font's atlas): now what it made can be shown
        void OnOrderDone(xresource_editor::library_mgr&, std::uint64_t, xresource::full_guid Guid, xresource_editor::compilation::order_outcome Outcome) noexcept
        {
            if (Guid != m_Document.m_Guid) return;
            if (Outcome == xresource_editor::compilation::order_outcome::success) m_bCompiled = true;
            else                                                                  m_bCompileFailed = true;
        }

        std::filesystem::file_time_type CompileStartTime() const noexcept { std::lock_guard Lock(m_CompileStartMutex); return m_CompileStart; }

        static void ToolbarHint(void* pUser, const char* pAction) noexcept { HintFor(static_cast<document_editor*>(pUser)->m_Actions, pAction); }
        static void ToolbarSave(void* pUser) noexcept    { auto R = static_cast<document_editor*>(pUser)->m_Undo.Query("Save");    (void)R; }
        static void ToolbarCompile(void* pUser) noexcept { auto R = static_cast<document_editor*>(pUser)->m_Undo.Query("Compile"); (void)R; }
        static void ToolbarCancel(void* pUser) noexcept  { auto R = static_cast<document_editor*>(pUser)->m_Undo.Query("CancelCompile"); (void)R; }

        void RenderToolbar() noexcept
        {
            toolbar_model Bar{};
            Bar.m_pUndo             = &m_Undo;
            Bar.m_bDirty            = m_Document.isDirty();
            Bar.m_bCanCompile       = m_Document.isLoaded();
            // The manager knows the order of this resource, whoever asked for it and whichever editor was open then: this one shows what it says
            // (an order is open until its whole tree is done: the compile of the resource may be over while what it made still compiles)
            if (auto Open = xresource_editor::g_LibMgr.FindOpenOrder(m_Document.m_Guid)) { m_CompilationLog = std::move(Open); Bar.m_bOrderOpen = true; }
            Bar.m_Log               = m_CompilationLog;
            Bar.m_pValidationErrors = &m_ValidationErrors;
            Bar.m_OnSave            = &document_editor::ToolbarSave;
            Bar.m_OnHint            = &document_editor::ToolbarHint;
            Bar.m_pOpenFeedback     = &m_Actions.m_bOpenFeedback;
            Bar.m_Subject           = AssetRef(m_Document.m_Guid);
            Bar.m_Guid              = m_Document.m_Guid;
            Bar.m_Library           = m_Document.m_LibraryGuid;
            Bar.m_OnCompile         = &document_editor::ToolbarCompile;
            Bar.m_OnCancel          = &document_editor::ToolbarCancel;
            Bar.m_pUser             = this;
            Bar.m_pEditor           = this;
            Bar.m_pDevice           = m_pDevice;
            RenderEditorToolbar(Bar);
        }

        void SetCompileStartTime(std::filesystem::file_time_type Time) noexcept { std::lock_guard Lock(m_CompileStartMutex); m_CompileStart = Time; }

        bool UsesDock(dock Where) const noexcept
        {
            return std::ranges::any_of(m_Panels, [&](const panel& P) { return P.m_Where == Where; });
        }

        // The dock node of a panel of the same side as P that is docked (left_bottom and bottom fall back to left and center); 0: none
        ImGuiID SiblingDockId(const panel& P) const noexcept
        {
            const auto DockOf = [&](dock Where) -> ImGuiID
            {
                for (const auto& Q : m_Panels)
                    if (&Q != &P && Q.m_Where == Where)
                        if (const auto* pWindow = ImGui::FindWindowByName(Q.m_Title.c_str()); pWindow && pWindow->DockId) return pWindow->DockId;
                return 0;
            };
            if (const ImGuiID Id = DockOf(P.m_Where); Id) return Id;
            if (P.m_Where == dock::left_bottom) return DockOf(dock::left);
            if (P.m_Where == dock::right_bottom) return DockOf(dock::right);
            if (P.m_Where == dock::bottom || P.m_Where == dock::bottom_wide) return DockOf(dock::bottom) ? DockOf(dock::bottom) : DockOf(dock::center);
            return 0;
        }

        void RenderPanels() noexcept
        {
            const auto WindowClass = DockClassForResource(m_Document.m_Guid);
            const ImGuiID DockId = ImGui::GetID((m_TypeName + "EditorDock" + (LayoutVersion() ? std::format("v{}", LayoutVersion()) : std::string{})).c_str());
            if (ImGui::DockBuilderGetNode(DockId) == nullptr)
            {
                ImGui::DockBuilderAddNode(DockId, ImGuiDockNodeFlags_DockSpace);
                ImGui::DockBuilderSetNodeSize(DockId, ImGui::GetContentRegionAvail());
                ImGuiID Left = 0, LeftBottom = 0, Right = 0, RightBottom = 0, Center = DockId, Bottom = 0, BottomWide = 0;
                if (UsesDock(dock::bottom_wide)) { ImGuiID Rest; ImGui::DockBuilderSplitNode(Center, ImGuiDir_Down, 0.32f, &BottomWide, &Rest); Center = Rest; }    // first: under everything
                if (UsesDock(dock::left))  { ImGuiID Rest; ImGui::DockBuilderSplitNode(Center, ImGuiDir_Left, LeftDockRatio(), &Left, &Rest); Center = Rest; }
                if (UsesDock(dock::right)) { ImGuiID Rest; ImGui::DockBuilderSplitNode(Center, ImGuiDir_Right, 0.35f, &Right, &Rest); Center = Rest; }
                if (UsesDock(dock::bottom)) { ImGuiID Rest; ImGui::DockBuilderSplitNode(Center, ImGuiDir_Down, BottomShare(), &Bottom, &Rest); Center = Rest; }
                if (UsesDock(dock::left_bottom)) { ImGuiID Rest; ImGui::DockBuilderSplitNode(Left, ImGuiDir_Down, 0.5f, &LeftBottom, &Rest); Left = Rest; }
                if (UsesDock(dock::right_bottom)) { ImGuiID Rest; ImGui::DockBuilderSplitNode(Right, ImGuiDir_Down, 0.5f, &RightBottom, &Rest); Right = Rest; }
                for (auto& P : m_Panels)
                {
                    ImGuiID Id = Center;
                    switch (P.m_Where)
                    {
                    case dock::left:        Id = Left;       break;
                    case dock::left_bottom: Id = LeftBottom; break;
                    case dock::right:       Id = Right;      break;
                    case dock::right_bottom: Id = RightBottom; break;
                    case dock::bottom:      Id = Bottom;     break;
                    case dock::bottom_wide: Id = BottomWide; break;
                    case dock::center:      break;
                    }
                    ImGui::DockBuilderDockWindow(P.m_Title.c_str(), Id);
                }
                ImGui::DockBuilderFinish(DockId);
            }
            ImGui::DockSpace(DockId, ImGui::GetContentRegionAvail(), ImGuiDockNodeFlags_None, &WindowClass);
            FinishFullEditorDockspace(DockId, m_Document.m_Guid);

            for (auto& P : m_Panels)
            {
                if (P.m_Shown && !P.m_Shown()) continue;        // not for this document: no window, so no tab in front of another panel
                ImGui::SetNextWindowClass(&WindowClass);
                // A panel with no saved place (added to the editor after its layout was saved: the dock space above is not built again) joins a
                // panel of its side, as a tab, instead of floating small in a corner
                if (ImGui::FindWindowSettingsByID(ImHashStr(P.m_Title.c_str())) == nullptr && ImGui::FindWindowByName(P.m_Title.c_str()) == nullptr)
                    if (const ImGuiID Sibling = SiblingDockId(P); Sibling != 0) ImGui::SetNextWindowDockID(Sibling, ImGuiCond_Always);
                if (!m_ShowPanel.empty() && P.m_Title.starts_with(m_ShowPanel + "##")) { ImGui::SetNextWindowFocus(); m_ShowPanel.clear(); }
                if (BeginEditorWindow(P.m_Title.c_str(), nullptr, P.m_Flags)) P.m_Render();      // the keys are live while this panel has the focus
                ImGui::End();
            }
            RenderExtraWindows(WindowClass);
        }

        // The whole editor window: a tab in the host's main dock space (icon + resource name) with the toolbar over a dock space of panels.
        void Render() noexcept override
        {
            char StableId[40];
            std::snprintf(StableId, sizeof(StableId), "%016llX%016llX", (unsigned long long)m_Document.m_Guid.m_Instance.m_Value, (unsigned long long)m_Document.m_Guid.m_Type.m_Value);
            char Title[256];
            FormatEditorRootTabTitle(Title, sizeof(Title), ResolveResourceDisplayName(m_Document.m_LibraryGuid, m_Document.m_Guid, m_TypeName.c_str()).c_str(), StableId);

            SetNextPeerEditorDockedInMainHost(ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(520, 640), ImGuiCond_FirstUseEver);
            PushFullEditorRootStyle();
            if (m_bRequestFocus) { ImGui::SetNextWindowFocus(); m_bRequestFocus = false; }

            ImGuiWindowFlags Flags = ImGuiWindowFlags_MenuBar;
#ifdef ImGuiWindowFlags_DockingAlwaysTabBar
            Flags |= ImGuiWindowFlags_DockingAlwaysTabBar;
#endif
            // What the compile did is handled every frame, whether or not this tab is the one showing: commands see the resource as it is now
            if (m_bCompileStarted.exchange(false)) OnCompileStarted();
            if (m_bCompiled) { m_bCompiled = false; OnCompiled(); }
            if (m_bCompileFailed) { m_bCompileFailed = false; OnCompileFailed(); }

            const bool bVisible = BeginEditorWindow(Title, &m_bOpen, Flags);        // ...and while the editor's own window does
            DrawEditorRootTabIcon(m_pDevice, m_Document.m_Guid.m_Type);          // every frame, even when the tab is not selected
            if (bVisible)
            {
                m_ValidationErrors.clear();
                if (m_Document.isLoaded()) m_Document.Validate(m_ValidationErrors);
                RenderToolbar();
                if (m_Document.isLoaded()) RenderPanels();
                else ImGui::Text("Failed to load the %s.", m_TypeName.c_str());
            }
            ImGui::End();
            PopFullEditorRootStyle();
        }
    };
}

#endif // XEDITOR_DOCUMENT_EDITOR_H
