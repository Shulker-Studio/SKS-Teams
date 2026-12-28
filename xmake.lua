add_rules("mode.debug", "mode.release")

add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")

option("target_type")
    set_default("server")
    set_showmenu(true)
    set_values("server", "client")
option_end()

option("sks_core_dir")
    set_default("../SKS-Core")
    set_showmenu(true)
    set_description("Local SKS-Core directory")
option_end()

option("sks_ranks_dir")
    set_default("../SKS-Ranks")
    set_showmenu(true)
    set_description("Optional local SKS-Ranks directory for header-only IRankService")
option_end()

add_requires("levilamina 26.60.*", {configs = {target_type = get_config("target_type")}})

add_requires("levibuildscript")

if not has_config("vs_runtime") then
    set_runtimes("MD")
end

target("SKS-Teams")
    add_rules("@levibuildscript/linkrule")
    add_rules("@levibuildscript/modpacker")
    if is_plat("windows") then
        add_defines("NOMINMAX", "UNICODE", "_HAS_CXX23=1")
        set_exceptions("none") -- To avoid conflicts with /EHa.
        add_cxflags("/EHa", "/utf-8", "/W4", "/w44265", "/w44289", "/w44296", "/w45263", "/w44738", "/w45204")
        add_cxflags(
            "/EHs",
            "-Wno-microsoft-cast",
            "-Wno-invalid-offsetof",
            "-Wno-c++2b-extensions",
            "-Wno-microsoft-include",
            "-Wno-overloaded-virtual",
            "-Wno-ignored-qualifiers",
            "-Wno-missing-field-initializers",
            "-Wno-potentially-evaluated-expression",
            "-Wno-pragma-system-header-outside-header",
            {tools = {"clang_cl"}}
        )
        set_toolchains("clang-cl")
    end
    add_packages("levilamina")
    set_kind("shared")
    set_languages("c++20")
    set_symbols("debug")
    add_headerfiles("include/(sks/teams/**.h)")
    add_files("src/**.cpp")
    add_includedirs("src", "include")
    on_load(function(target)
        local core_dir = get_config("sks_core_dir") or "../SKS-Core"
        if not path.is_absolute(core_dir) then
            core_dir = path.join(os.projectdir(), core_dir)
        end
        assert(os.isdir(core_dir), "SKS-Core directory not found: " .. core_dir)
        target:add("includedirs", path.join(core_dir, "include"))
        target:add("linkdirs", path.join(core_dir, "build", "windows", "x64", "release"))
        target:add("linkdirs", path.join(core_dir, "bin", "SKS-Core"))
        target:add("links", "SKS-Core")

        local ranks_dir = get_config("sks_ranks_dir") or "../SKS-Ranks"
        if not path.is_absolute(ranks_dir) then
            ranks_dir = path.join(os.projectdir(), ranks_dir)
        end
        local ranks_inc = path.join(ranks_dir, "include")
        if os.isfile(path.join(ranks_inc, "sks", "ranks", "IRankService.h")) then
            target:add("includedirs", ranks_inc)
        end
    end)
    after_build(function(target)
        local langdir = path.join(os.projectdir(), "lang")
        if os.isdir(langdir) then
            local outputdir = path.join(os.projectdir(), "bin", target:name(), "lang")
            os.mkdir(outputdir)
            os.cp(path.join(langdir, "*"), outputdir)
        end
    end)
    if is_config("target_type", "server") then
    --  add_includedirs("src-server")
    --  add_files("src-server/**.cpp")
    else
    --  add_includedirs("src-client")
    --  add_files("src-client/**.cpp")
    end
