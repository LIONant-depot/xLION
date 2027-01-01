#ifndef LEVEL_EDITOR_COMMANDS_MAKE_MATERIAL_H
#define LEVEL_EDITOR_COMMANDS_MAKE_MATERIAL_H
#pragma once

// MakeMaterial   - one line makes a material of the project from pictures: a texture for each picture (colour, and a normal and an
//                  ORME picture when given), a material instance of the standard material that shows them, all compiled.
// MaterialStatus - how that went: working (which step), done (the material's id) or failed (the line and the editor's answer).
//
// Nothing new is done here: the lines are the ones a person can type (CreateAsset, OpenResourceEditor, SetProperty, SetMaterial,
// SetOverride, Compile, CompileStatus, CloseResourceEditor). They take several frames (an editor opened now is reached by its name
// from the next frame; a compile runs beside the editor), so MakeMaterial answers at once and a frame task runs one line a frame.
#include <filesystem>
#include <map>
#include <random>

namespace level_editor::commands
{
    struct make_material_job
    {
        struct step { int m_Kind = 0; std::string m_Text, m_What, m_Makes; };       // 0: run the line, 1: wait for the compile of the editor named, 2: run, whatever it answers
        std::vector<step> m_Steps;
        std::size_t       m_iStep   = 0;
        int               m_Frames  = 0;          // frames spent on the step
        int               m_State   = 0;          // 0 working, 1 done, 2 failed
        std::string       m_Why, m_Instance;
        std::vector<std::string> m_Made, m_Open;   // the assets made so far and the editors still open, by name: what a failure leaves behind
        std::filesystem::path m_Notes; std::string m_Note;       // the line for MATERIALS.md, written when the material is done
        int               m_Task    = 0;

        void Frame() noexcept
        {
            auto* pHost = xeditor::host::current();
            if (!pHost || m_State != 0) return;
            if (m_iStep >= m_Steps.size())
            {
                m_State = 1;
                if (!m_Note.empty())
                {
                    std::error_code Ec; const bool bNew = !std::filesystem::exists(m_Notes, Ec);
                    if (std::ofstream F(m_Notes, std::ios::app); F) { if (bNew) F << "# The materials of this project: where their pictures come from\n"; F << m_Note; }
                }
                return;
            }
            auto& S = m_Steps[m_iStep];
            if (m_Frames++ < 2) return;                                    // an editor opened by the step before is listed by now
            if (S.m_Kind == 1)
            {
                if (m_Frames % 20) return;
                const std::string A = pHost->dispatch(std::format("{}\\CompileStatus -Lines 6", S.m_Text));
                if (A.starts_with("state: success")) { ++m_iStep; m_Frames = 0; return; }
                if (A.starts_with("state: failed") || A.starts_with("state: cancelled") || !A.starts_with("state: ")) { m_State = 2; m_Why = std::format("{}: {}", S.m_What, A); return; }
                if (m_Frames > 60 * 60 * 20) { m_State = 2; m_Why = S.m_What + ": it still compiles after a long time; CompileStatus of that editor says more"; }
                return;
            }
            const std::string A = pHost->dispatch(S.m_Text);
            if (S.m_Kind == 0 && !A.empty() && !A.starts_with("Compile: saved") && !A.starts_with("ok:") && !A.starts_with("at_limit:") && !A.starts_with("clamped:")) { m_State = 2; m_Why = std::format("{} (the line: {}) answered: {}", S.m_What, S.m_Text, A); return; }
            if (!S.m_Makes.empty()) { m_Made.push_back(S.m_Makes); }
            if (S.m_Text.starts_with("OpenResourceEditor") && m_Made.size()) m_Open.push_back(m_Made.back());
            if (S.m_Text.starts_with("CloseResourceEditor")) m_Open.clear();
            ++m_iStep; m_Frames = 0;
        }
        // What a failure leaves in the project, in words a person can act on
        std::string Left() const
        {
            if (m_Made.empty()) return "Nothing was made: the project is as it was.";
            std::string Out = "Left in the project (Asset Browser): ";
            for (std::size_t i = 0; i < m_Made.size(); ++i) Out += std::format("{}'{}'", i ? ", " : "", m_Made[i]);
            Out += ".";
            if (!m_Open.empty()) Out += " Their editors are still open, so the fault can be looked at and corrected there (then Compile, which also saves).";
            Out += " To start again, delete them in the Asset Browser and give the line again, or give another -Name.";
            return Out;
        }
    };
    inline std::map<std::string, make_material_job>& MakeMaterialJobs() noexcept { static std::map<std::string, make_material_job> s; return s; }

    struct make_material_cmd : xundo::query_command_base
    {
        make_material_cmd(xundo::system& System, void* pDataBase) noexcept : xundo::query_command_base(System, "MakeMaterial", pDataBase) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override
        {
            return "Makes a material of the project from pictures, in one line: a texture for each picture and a material instance of the standard material that shows them, all compiled. "
                   "It answers at once; MaterialStatus says when it is done. A parts file then names the material by -Name. The pictures must lie in the project's folder (copy them in first). "
                   "-ORME is one picture with occlusion, roughness and metal in its red, green and blue. "
                   "Usage: MakeMaterial -Name \"Parts oak\" -Color Assets/Wood/oak.png [-Normal picture] [-ORME picture] [-Folder folderguid] [-Source \"where the pictures come from\"] [-Licence \"CC0\"]";
        }
        void RegisterArguments() noexcept override
        {
            m_hName    = m_Parser.addOption("Name",    "The material's name, as a parts file will write it", true, 1);
            m_hColor   = m_Parser.addOption("Color",   "The colour picture (png, tga, jpg ...), a path in the project", true, 1);
            m_hNormal  = m_Parser.addOption("Normal",  "The normal picture (tangent space); without it the surface is flat", false, 1);
            m_hORME    = m_Parser.addOption("ORME",    "One picture: occlusion, roughness, metal in R, G, B; without it the material's own values", false, 1);
            m_hFolder  = m_Parser.addOption("Folder",  "The Asset Browser folder they appear in, 32 hex digits (default: the project's top folder)", false, 1);
            m_hSource  = m_Parser.addOption("Source",  "Where the pictures come from, written into the project's MATERIALS.md", false, 1);
            m_hLicence = m_Parser.addOption("Licence", "Their licence, written into the project's MATERIALS.md", false, 1);
        }
        std::string Query() noexcept override
        {
            auto Arg = [&](xcmdline::parser::handle H) { std::string S; if (m_Parser.hasOption(H)) if (auto A = m_Parser.getOptionArgAs<std::string>(H, 0); !std::holds_alternative<xerr>(A)) S = std::get<std::string>(A); return S; };
            const std::string Name = Arg(m_hName), Color = Arg(m_hColor), Normal = Arg(m_hNormal), Orme = Arg(m_hORME);
            if (Name.empty() || Color.empty()) return "MakeMaterial: it needs -Name and -Color";
            if (Name.find_first_of("\\/\"") != std::string::npos) return "MakeMaterial: the name may not hold \\ / or \" (an editor is reached by Name\\Command)";
            if (auto It = MakeMaterialJobs().find(Name); It != MakeMaterialJobs().end() && It->second.m_State == 0) return std::format("MakeMaterial: '{}' is being made right now; MaterialStatus -Name \"{}\" says how far it is", Name, Name);

            // The project's own library, and the pictures inside the project
            const std::filesystem::path Root = xresource_editor::g_LibMgr.m_ProjectPath;
            std::string Library;
            for (auto& Lib : xresource_editor::g_LibMgr.m_mLibraryDB) if (Lib.second->m_Library.m_bRootProject) Library = xresource_editor::commands::FormatLibraryGuid(Lib.first);
            if (Library.empty()) return "MakeMaterial: no project is open";
            auto Picture = [&](const std::string& Given, const char* pWhat, std::string& Out) -> std::string
            {
                Out.clear(); if (Given.empty()) return {};
                std::error_code Ec;
                std::filesystem::path P = std::filesystem::path(Given); if (P.is_relative()) P = Root / P;
                P = std::filesystem::weakly_canonical(P, Ec);
                if (Ec || !std::filesystem::is_regular_file(P, Ec)) return std::format("MakeMaterial: the {} picture '{}' is not there (a path in the project's folder, or a full one)", pWhat, Given);
                const auto Rel = P.lexically_relative(std::filesystem::weakly_canonical(Root, Ec));
                if (Rel.empty() || *Rel.begin() == "..") return std::format("MakeMaterial: the {} picture '{}' lies outside the project. Copy it into the project's folder first, so that the project still builds on another PC", pWhat, Given);
                Out = Rel.string(); for (auto& c : Out) if (c == '/') c = '\\';
                return {};
            };
            std::string C, N, O;
            if (auto E = Picture(Color, "colour", C); !E.empty()) return E;
            if (auto E = Picture(Normal, "normal", N); !E.empty()) return E;
            if (auto E = Picture(Orme, "ORME", O); !E.empty()) return E;

            // No asset of these names yet (a texture or a material instance, outside the trash)
            const std::uint64_t TextureType = 0x6701D481518BD833ull, InstanceType = 0xB673C5DA4A4A70ADull;
            std::vector<std::string> Names = { Name, Name + " colour" }; if (!N.empty()) Names.push_back(Name + " normal"); if (!O.empty()) Names.push_back(Name + " ORME");
            std::string Taken; std::set<std::uint64_t> Ids;
            for (auto& Lib : xresource_editor::g_LibMgr.m_mLibraryDB)
                for (const std::uint64_t Type : { TextureType, InstanceType })
                    Lib.second->m_InfoByTypeDataBase.FindAsReadOnly(xresource::type_guid{ Type }, [&](const std::unique_ptr<xresource_editor::library_db::info_db>& InfoDB)
                    {
                        for (auto& I : InfoDB->m_InfoDataBase)
                        {
                            Ids.insert(I.first.m_Value);
                            const auto& Info = I.second.m_Info;
                            if (!Info.m_RscLinks.empty() && Info.m_RscLinks[0] == xresource_editor::folder::trash_guid_v) continue;
                            if (std::find(Names.begin(), Names.end(), Info.m_Name) != Names.end()) Taken = Info.m_Name;
                        }
                    });
            if (!Taken.empty()) return std::format("MakeMaterial: the project already has '{}'. Take another -Name, or delete that one first", Taken);

            std::random_device Rd; std::mt19937_64 Gen((std::uint64_t(Rd()) << 32) ^ Rd());
            auto NewId = [&] { std::uint64_t V; do V = Gen() | 1ull; while (Ids.count(V)); Ids.insert(V); return std::format("{:016X}", V); };
            const std::string Parent = m_Parser.hasOption(m_hFolder) ? Arg(m_hFolder) : Library + "C4D90C5F0CC43021";

            make_material_job J;
            auto Run = [&](std::string Line, std::string What, int Kind = 0) { J.m_Steps.push_back({ Kind, std::move(Line), std::move(What) }); };
            struct made { std::string m_Name, m_Id, m_Sampler; }; std::vector<made> Textures;
            auto Texture = [&](const char* pKind, const char* pUsage, const char* pSampler, const std::string& File)
            {
                if (File.empty()) return;
                const std::string TName = std::format("{} {}", Name, pKind), Id = NewId(), What = std::format("the {} texture", pKind);
                Run(std::format("CreateAsset -Library {} -Type {:016X} -Asset {}{:016X} -Parent {} -Name \"{}\"", Library, TextureType, Id, TextureType, Parent, TName), What);
                J.m_Steps.back().m_Makes = TName;
                Run(std::format("OpenResourceEditor -Asset {}{:016X} -Library {}", Id, TextureType, Library), What);
                Run(std::format("{}\\SetProperty -Path Texture/Usage -Value {}", TName, pUsage), What);
                if (std::string_view(pUsage) == "ORME")
                {
                    // one picture, its red, green and blue: a texture of this use takes each channel apart. Emissive stays 0 (a picture
                    // without an alpha would otherwise glow all over)
                    Run(std::format("{}\\SetProperty -Path Texture/InputType -Value ORME_INPUT", TName), What);
                    for (auto& [pChannel, pFrom] : { std::pair{ "Occlusion (R)", "R" }, std::pair{ "Roughness (G)", "G" }, std::pair{ "Metallic (B)", "B" } })
                    {
                        Run(std::format("{}\\SetProperty -Path \"Texture/Input/{}/Copy From\" -Value {}", TName, pChannel, pFrom), What);
                        Run(std::format("{}\\SetProperty -Path \"Texture/Input/{}/FileName\" -Value \"{}\"", TName, pChannel, File), What);
                    }
                }
                else Run(std::format("{}\\SetProperty -Path Texture/Input/Filename -Value \"{}\"", TName, File), What);
                Run(std::format("{}\\Compile", TName), What);
                Textures.push_back({ TName, Id, pSampler });
            };
            Texture("colour", "COLOR", "@SamplerAlbedo", C);
            Texture("normal", "TANGENT_NORMAL", "@SamplerNormal", N);
            Texture("ORME", "ORME", "@SamplerORME", O);
            for (auto& T : Textures) J.m_Steps.push_back({ 1, T.m_Name, std::format("the compile of '{}'", T.m_Name) });
            const std::string Id = NewId();
            J.m_Instance = std::format("{}{:016X}", Id, InstanceType);
            Run(std::format("CreateAsset -Library {} -Type {:016X} -Asset {} -Parent {} -Name \"{}\"", Library, InstanceType, J.m_Instance, Parent, Name), "the material");
            J.m_Steps.back().m_Makes = Name;
            Run(std::format("OpenResourceEditor -Asset {} -Library {}", J.m_Instance, Library), "the material");
            Run(std::format("{}\\SetMaterial -Material 8D45F86DC5F2C003", Name), "the material");
            for (auto& T : Textures) Run(std::format("{}\\SetOverride -Id {} -Value {}", Name, T.m_Sampler, T.m_Id), "the material");
            Run(std::format("{}\\Compile", Name), "the material");
            J.m_Steps.push_back({ 1, Name, "the compile of the material" });
            for (auto& T : Textures) Run(std::format("CloseResourceEditor -Asset {}{:016X} -Save true", T.m_Id, TextureType), "closing", 2);
            Run(std::format("CloseResourceEditor -Asset {} -Save true", J.m_Instance), "closing", 2);

            // Where the pictures come from, kept beside the materials: a licence nobody wrote down is a question later
            const std::string Source = Arg(m_hSource), Licence = Arg(m_hLicence);
            if (!Source.empty() || !Licence.empty())
            {
                std::error_code Ec;
                J.m_Notes = Root / "Assets" / "Parts" / "MATERIALS.md";
                if (!std::filesystem::exists(J.m_Notes, Ec)) J.m_Notes = Root / "Assets" / "MATERIALS.md";
                J.m_Note = std::format("\n- {} ({}): pictures {}{}{}. Source: {}. Licence: {}. Made by MakeMaterial; the licence is as the maker said, not read at the source.\n"
                    , Name, J.m_Instance, C, N.empty() ? "" : ", " + N, O.empty() ? "" : ", " + O, Source.empty() ? "not said" : Source, Licence.empty() ? "not said" : Licence);
            }

            auto& Job = MakeMaterialJobs()[Name];
            if (Job.m_Task) xeditor::g_FrameTasks.Remove(Job.m_Task);
            Job = std::move(J);
            Job.m_Task = xeditor::g_FrameTasks.Add([Name]
            {
                auto It = MakeMaterialJobs().find(Name); if (It == MakeMaterialJobs().end()) return;
                It->second.Frame();
                if (It->second.m_State != 0) { const int Task = It->second.m_Task; It->second.m_Task = 0; xeditor::g_FrameTasks.Remove(Task); }
            });
            return std::format("MakeMaterial: started '{}' ({} texture{}, material instance {}). MaterialStatus -Name \"{}\" says when it is done", Name, Textures.size(), Textures.size() == 1 ? "" : "s", Job.m_Instance, Name);
        }
        xcmdline::parser::handle m_hName, m_hColor, m_hNormal, m_hORME, m_hFolder, m_hSource, m_hLicence;
    };

    // NewId: an id for a new asset, so that nobody has to make one up ("16 hex digits, the last one odd").
    struct new_id_cmd : xundo::query_command_base
    {
        new_id_cmd(xundo::system& System, void* pDataBase) noexcept : xundo::query_command_base(System, "NewId", pDataBase) {}
        const char* getCommandHelp() const noexcept override { return "An id for a new asset: 16 hex digits nobody uses yet. Put the kind's id after it for CreateAsset -Asset (a model: E5359948C52D26D1). Usage: NewId"; }
        void RegisterArguments() noexcept override {}
        std::string Query() noexcept override
        {
            std::random_device Rd; std::mt19937_64 Gen((std::uint64_t(Rd()) << 32) ^ Rd());
            return std::format("{:016X}", Gen() | 1ull);      // the low bit marks an id (an even one is read as a pointer)
        }
    };

    struct material_status_cmd : xundo::query_command_base
    {
        material_status_cmd(xundo::system& System, void* pDataBase) noexcept : xundo::query_command_base(System, "MaterialStatus", pDataBase) { RegisterArguments(); }
        const char* getCommandHelp() const noexcept override { return "How a MakeMaterial of this run of the editor went: working (which step), done (the material's id), or failed (the step and the editor's answer). Usage: MaterialStatus -Name \"Parts oak\""; }
        void RegisterArguments() noexcept override { m_hName = m_Parser.addOption("Name", "The name given to MakeMaterial", true, 1); }
        std::string Query() noexcept override
        {
            auto A = m_Parser.getOptionArgAs<std::string>(m_hName, 0);
            if (std::holds_alternative<xerr>(A)) return "MaterialStatus: it needs -Name";
            const std::string Name = std::get<std::string>(A);
            auto It = MakeMaterialJobs().find(Name);
            if (It == MakeMaterialJobs().end()) return std::format("MaterialStatus: no MakeMaterial for '{}' in this run of the editor", Name);
            auto& J = It->second;
            if (J.m_State == 1) return std::format("done: '{}' is material instance {}. A parts file names it \"{}\" in its Material record's Path", Name, J.m_Instance, Name);
            if (J.m_State == 2) return std::format("failed: {}\n{}", J.m_Why, J.Left());
            return std::format("working: step {} of {}, {}", J.m_iStep + 1, J.m_Steps.size(), J.m_iStep < J.m_Steps.size() ? J.m_Steps[J.m_iStep].m_What : std::string("finishing"));
        }
        xcmdline::parser::handle m_hName;
    };
}
#endif
