#ifndef LevelEditor_COMMANDS_ACTIONS_H
#define LevelEditor_COMMANDS_ACTIONS_H
#pragma once

// ListActions / ListGestures / RunAction / PressKeys / ExplainLastKey - the AI/CLI face of the actions (keys, menus, toolbar buttons;
// see dependencies/actions.imgui and documentation/Editors/actions_and_keybindings.md). QUERY commands, like Say/Exit: pressing
// a key is not itself an undo step - an action that edits a document goes through xeditor::Run, which is what records the step.
//
// PressKeys resolves a chord exactly like a real key press (focus, then hover, then the host's own, innermost first) and says
// what happened - so the smoke tests can check every binding without sending OS keyboard input, which has never been reliable.
//
// All four need the UI's ximgui::actions::context, which the graphical build provides as a host service; the headless build has
// none (no window, no keys) and says so.
#include "dependencies/xundo/source/xundo_system.h"
#include "dependencies/xeditor/include/xeditor/commands.h"

namespace level_editor::commands
{
    inline ximgui::actions::context* ActionContext() noexcept
    {
        auto* pHost = xeditor::host::current();
        return pHost ? pHost->find<ximgui::actions::context>() : nullptr;
    }

    inline constexpr const char* kNoActions = "No actions here: this build has no UI";

    struct list_actions_query_cmd : xundo::query_command_base
    {
        list_actions_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "ListActions", nullptr) {}
        const char* getCommandHelp() const noexcept override
        {
            return "Lists the actions that are live in the editor right now: path, keys, and 'ok' or why they cannot run. Usage: ListActions";
        }
        void RegisterArguments() noexcept override {}
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            return pCtx ? pCtx->List() : kNoActions;
        }
    };

    struct list_gestures_query_cmd : xundo::query_command_base
    {
        list_gestures_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "ListGestures", nullptr) {}
        const char* getCommandHelp() const noexcept override
        {
            return "Lists the mouse gestures the editor's surfaces declare: surface, what the mouse does (LMB click, RMB drag...), and its name. Usage: ListGestures";
        }
        void RegisterArguments() noexcept override {}
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            return pCtx ? pCtx->ListGestures() : kNoActions;
        }
    };

    struct list_keymaps_query_cmd : xundo::query_command_base
    {
        list_keymaps_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "ListKeymaps", nullptr) {}
        const char* getCommandHelp() const noexcept override
        {
            return "Lists the keymaps your own keys can sit on, and which one they do now. Usage: ListKeymaps";
        }
        void RegisterArguments() noexcept override {}
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            if (!pCtx->m_Presets.m_List) return "No keymap is loaded";
            std::string S = std::format("based on: {}\n", pCtx->m_Presets.m_Base.empty() ? "(the defaults)" : pCtx->m_Presets.m_Base);
            for (const auto& Name : pCtx->m_Presets.m_List()) S += Name + "\n";
            return S;
        }
    };

    struct use_keymap_query_cmd : xundo::query_command_base
    {
        use_keymap_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "UseKeymap", nullptr) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Makes your own keys sit on another keymap (a preset in Project.config/Keymaps); no -Name goes back to the defaults. Usage: UseKeymap [-Name Vim]";
        }
        void RegisterArguments() noexcept override { m_hName = m_Parser.addOption("Name", "The keymap's name (see ListKeymaps)", false, 1); }
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            if (!pCtx->m_Presets.m_SetBase) return "No keymap is loaded";
            auto Arg = m_Parser.getOptionArgAs<std::string>(m_hName, 0);
            const std::string Name = std::holds_alternative<xerr>(Arg) ? std::string{} : std::get<std::string>(Arg);
            if (!Name.empty())
            {
                const auto All = pCtx->m_Presets.m_List();
                if (std::find(All.begin(), All.end(), Name) == All.end()) return std::format("UseKeymap: no keymap named '{}'", Name);
            }
            pCtx->m_Presets.m_SetBase(Name);
            return Name.empty() ? "Your keys sit on the defaults" : std::format("Your keys sit on {}", Name);
        }
        xcmdline::parser::handle m_hName;
    };

    struct save_keymap_as_query_cmd : xundo::query_command_base
    {
        save_keymap_as_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "SaveKeymapAs", nullptr) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Saves the keys you have changed (and the toolbars) as a new keymap in Project.config/Keymaps that others can sit on. Usage: SaveKeymapAs -Name Vim";
        }
        void RegisterArguments() noexcept override { m_hName = m_Parser.addOption("Name", "The new keymap's name", true, 1); }
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            if (!pCtx->m_Presets.m_SaveAs) return "No keymap is loaded";
            auto Arg = m_Parser.getOptionArgAs<std::string>(m_hName, 0);
            if (std::holds_alternative<xerr>(Arg)) return "SaveKeymapAs: bad arguments";
            const std::string Why = pCtx->m_Presets.m_SaveAs(std::get<std::string>(Arg));
            return Why.empty() ? std::format("Saved as {}", std::get<std::string>(Arg)) : std::format("SaveKeymapAs: {}", Why);
        }
        xcmdline::parser::handle m_hName;
    };

    struct action_problems_query_cmd : xundo::query_command_base
    {
        action_problems_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "ActionProblems", nullptr) {}
        const char* getCommandHelp() const noexcept override
        {
            return "Lists what is wrong with the keys setup: keymaps that did not load, keys that do not parse, two actions on one key. Usage: ActionProblems";
        }
        void RegisterArguments() noexcept override {}
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            const auto Text = pCtx->Validate();
            return Text.empty() ? std::string("No problems") : Text;
        }
    };

    struct run_action_query_cmd : xundo::query_command_base
    {
        run_action_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "RunAction", nullptr) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Runs a live action by its path, as the menu item or key would. With two editors of one kind open (two Levels), -In names the one meant by its tab's title; without it the action goes where the person is working, or to the one editor on screen, and is refused when two fit. Replies 'Ran <path> in <editor>' or why it did not run. Usage: RunAction -Path Level/Save [-In Soccer]";
        }
        void RegisterArguments() noexcept override
        {
            m_hPath = m_Parser.addOption("Path", "The action's path (see ListActions)", true, 1);
            m_hIn   = m_Parser.addOption("In",   "The editor it is meant for, by its tab's title (a Level's or a resource's name, as 'list' gives them)", false, 1);
        }
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            auto Arg = m_Parser.getOptionArgAs<std::string>(m_hPath, 0);
            if (std::holds_alternative<xerr>(Arg)) return "RunAction: bad arguments";
            const auto& Path = std::get<std::string>(Arg);
            auto InArg = m_Parser.getOptionArgAs<std::string>(m_hIn, 0);
            const std::string In = std::holds_alternative<xerr>(InArg) ? std::string{} : std::get<std::string>(InArg);
            std::string RanOn;
            const auto Why = pCtx->RunPath(Path, In, &RanOn);
            if (!Why.empty()) return std::format("{} did not run: {}", Path, Why);
            return RanOn.empty() ? std::format("Ran {}", Path) : std::format("Ran {} in {}", Path, RanOn);
        }
        xcmdline::parser::handle m_hPath, m_hIn;
    };

    // A program that presses real keys must first give them to one panel, as a click would: the keys go to ImGui's focused window
    // (NavWindow, which RunPath and the key router read). Matches a window by its title, the part before "##" (a tab's title).
    struct focus_panel_query_cmd : xundo::query_command_base
    {
        focus_panel_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "FocusPanel", nullptr) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Gives the keyboard to a panel by its title (a Level's or a resource's name, or a panel such as Assets), as a click on it would. Replies 'Focused <title>' or the titles it could be. Usage: FocusPanel -Name MyTestLevel";
        }
        void RegisterArguments() noexcept override { m_hName = m_Parser.addOption("Name", "The panel's title, as its tab shows it", true, 1); }
        std::string Query() noexcept override
        {
            ImGuiContext* g = ImGui::GetCurrentContext();
            if (!g) return kNoActions;
            auto Arg = m_Parser.getOptionArgAs<std::string>(m_hName, 0);
            if (std::holds_alternative<xerr>(Arg)) return "FocusPanel: bad arguments";
            const auto& Name = std::get<std::string>(Arg);
            auto Title = [](const char* p)         // the tab's text: before "##", without the icon and the spaces before the name
            {
                std::string_view s(p); s = s.substr(0, s.find("##"));
                while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
                if (const auto k = s.rfind("  "); k != std::string_view::npos) s = s.substr(k + 2);
                while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
                return s;
            };
            std::vector<ImGuiWindow*> Hits; std::string All;
            for (ImGuiWindow* w : g->Windows)
            {
                if ((w->Flags & ImGuiWindowFlags_ChildWindow) && !w->DockIsActive && !w->DockNode) continue;   // (a docked panel counts: a Level's named tab sits docked inside its editor)
                if (Title(w->Name).empty()) continue;
                if (Title(w->Name) == Name) Hits.push_back(w);
                else if (All.size() < 400) All += std::format("{}{}", All.empty() ? "" : ", ", Title(w->Name));
            }
            if (Hits.size() != 1) return Hits.empty() ? std::format("FocusPanel: no panel '{}' (there are: {})", Name, All) : std::format("FocusPanel: {} panels are titled '{}'", Hits.size(), Name);
            ImGui::FocusWindow(Hits[0]);
            return std::format("Focused {}", Name);
        }
        xcmdline::parser::handle m_hName;
    };

    struct bind_key_query_cmd : xundo::query_command_base
    {
        bind_key_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "BindKey", nullptr) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Binds an action to other keys in YOUR keymap file (Project.config/Keymaps/<user>.keymap.txt); no -Keys unbinds it. Usage: BindKey -Path Level/Redo [-Keys Ctrl+Shift+R]";
        }
        void RegisterArguments() noexcept override
        {
            m_hPath = m_Parser.addOption("Path", "The action's path (see ListActions)",             true,  1);
            m_hKeys = m_Parser.addOption("Keys", "The keys, e.g. Ctrl+Shift+D or A,B; none = unbound", false, 1);
        }
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            auto PathArg = m_Parser.getOptionArgAs<std::string>(m_hPath, 0);
            if (std::holds_alternative<xerr>(PathArg)) return "BindKey: bad arguments";
            const auto  Path = std::get<std::string>(PathArg);
            auto        KeysArg = m_Parser.getOptionArgAs<std::string>(m_hKeys, 0);
            const auto  Keys = std::holds_alternative<xerr>(KeysArg) ? std::string{} : std::get<std::string>(KeysArg);

            bool bKnown = false;
            for (auto& [pObj, Actions] : pCtx->Types()) for (auto& A : Actions) bKnown |= (A.m_Path == Path);
            if (!bKnown) return std::format("BindKey: no known action '{}'", Path);
            if (!Keys.empty() && ximgui::actions::ParseChords(Keys).empty()) return std::format("BindKey: '{}' is not a key chord", Keys);

            // The same check the keymap page's "Set key" does before it asks Replace / Cancel: another action of the same scope on that key.
            std::string Clash;
            for (const ImGuiKeyChord C : ximgui::actions::ParseChords(Keys))
                if (const std::string Other = pCtx->FindClash(Path, C); !Other.empty()) { Clash = std::format(" ({} is also on {})", Other, ximgui::actions::ChordName(C)); break; }

            pCtx->SetKeys(Path, Keys);
            return Keys.empty() ? std::format("{} is unbound", Path) : std::format("{} is bound to {}{}", Path, Keys, Clash);
        }
        xcmdline::parser::handle m_hPath, m_hKeys;
    };

    struct reset_key_query_cmd : xundo::query_command_base
    {
        reset_key_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "ResetKey", nullptr) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Takes an action's keys out of YOUR keymap file, so it follows the preset / default again. Usage: ResetKey -Path Level/Redo";
        }
        void RegisterArguments() noexcept override { m_hPath = m_Parser.addOption("Path", "The action's path (see ListActions)", true, 1); }
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            auto PathArg = m_Parser.getOptionArgAs<std::string>(m_hPath, 0);
            if (std::holds_alternative<xerr>(PathArg)) return "ResetKey: bad arguments";
            pCtx->ResetKeys(std::get<std::string>(PathArg));
            return std::format("{} follows the default again", std::get<std::string>(PathArg));
        }
        xcmdline::parser::handle m_hPath;
    };

    struct press_keys_query_cmd : xundo::query_command_base
    {
        press_keys_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "PressKeys", nullptr) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Presses a key chord the way the keyboard would and says which action it reached, or why none ran. Usage: PressKeys -Keys Ctrl+Shift+D";
        }
        void RegisterArguments() noexcept override { m_hKeys = m_Parser.addOption("Keys", "A chord such as Ctrl+Z, F2 or Space", true, 1); }
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            auto Arg = m_Parser.getOptionArgAs<std::string>(m_hKeys, 0);
            if (std::holds_alternative<xerr>(Arg)) return "PressKeys: bad arguments";
            const auto Chord = ximgui::actions::ParseChord(std::get<std::string>(Arg));
            if (Chord == 0) return std::format("PressKeys: '{}' is not a key chord", std::get<std::string>(Arg));
            return Describe(pCtx->Press(Chord), std::get<std::string>(Arg));
        }

        static std::string Describe(const ximgui::actions::input_result& R, const std::string& Keys)
        {
            if (!R.m_bMatched) return std::format("{}: no live action is bound to it", Keys);
            if (R.m_bRan)      return std::format("{} -> {}", R.m_Keys, R.m_Path);
            return std::format("{} -> {} did not run: {}", R.m_Keys, R.m_Path, R.m_Reason.empty() ? "it reported a failure" : R.m_Reason);
        }
        xcmdline::parser::handle m_hKeys;
    };

    struct explain_last_key_query_cmd : xundo::query_command_base
    {
        explain_last_key_query_cmd(xundo::system& System, void*) noexcept : query_command_base(System, "ExplainLastKey", nullptr) {}
        const char* getCommandHelp() const noexcept override
        {
            return "Says which action the last key that reached one went to, and whether it ran. Usage: ExplainLastKey";
        }
        void RegisterArguments() noexcept override {}
        std::string Query() noexcept override
        {
            auto* pCtx = ActionContext();
            if (!pCtx) return kNoActions;
            if (!pCtx->m_Last.m_bMatched) return "No key has reached an action yet";
            return press_keys_query_cmd::Describe(pCtx->m_Last, pCtx->m_Last.m_Keys);
        }
    };
}

#endif // LevelEditor_COMMANDS_ACTIONS_H
