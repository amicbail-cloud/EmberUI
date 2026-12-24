set_xmakever("3.0.0")

includes("lib/commonlibsse-ng")

set_project("EmberUI")
set_version("0.1.12")
set_license("GPL-3.0")
set_languages("c++23")
set_warnings("allextra")
add_defines("UNICODE", "_UNICODE")

set_policy("package.requires_lock", true)
add_rules("mode.release")

target("EmberUI")
    add_deps("commonlibsse-ng")
    add_rules("commonlibsse-ng.plugin", {
        name = "EmberUI",
        author = "amicbail",
        description = "EmberUI HUD for Skyrim on PrismaUI"
    })
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
    set_pcxxheader("src/pch.h")
    add_syslinks("user32", "kernel32")
