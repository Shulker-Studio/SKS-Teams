add_rules("mode.debug", "mode.release")

add_repositories("levimc-repo https://github.com/LiteLDev/xmake-repo.git")
add_repositories("shulker-repo https://github.com/Shulker-Studio/xmake-repo.git")

option("target_type")
    set_default("server")
    set_showmenu(true)
    set_values("server", "client")
option_end()

add_requires("levilamina 26.60.*", {configs = {target_type = get_config("target_type")}})
add_requires("sks-core ec7e358ceb4758fc5b88c7ae1894ce6473571950", {configs = {target_type = get_config("target_type")}})
add_requires("sks-ranks-api 4e1ce0565d0e18f90081b07e4e69a2f90da2a4c2")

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
    add_packages("levilamina", "sks-core", "sks-ranks-api")
    set_kind("shared")
    set_languages("c++20")
    set_symbols("debug")
    add_headerfiles("include/(sks/teams/**.h)")
    add_files("src/**.cpp")
    add_includedirs("src", "include")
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
