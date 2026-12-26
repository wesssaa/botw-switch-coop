using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Kijkversie (bouwen met KIJKEN): de gewone launcher om te bekijken, met alles in de map ernaast. Een eigen werkmap en een
/// nagemaakte Ryujinx met verzonnen profielen; de echte instellingen worden niet gelezen en niet geschreven. Spelen, installeren
/// en alles wat buiten die map komt staat uit. In een gewone launcher is <see cref="On"/> altijd onwaar.
/// </summary>
static class LookOnly
{
#if KIJKEN
    public static readonly bool On = true;
#else
    public static readonly bool On = false;
#endif

    static string Root => Path.Combine(AppContext.BaseDirectory, "kijkmap");
    public static string DataDir => Path.Combine(Root, "ryujinx", "portable");
    public static string Text => L.T("Alleen kijken: je spel en je echte instellingen veranderen niet.", "Look only: your game and your real settings do not change.");

    /// <summary>Nog voor er iets gelezen wordt.</summary>
    public static void Prepare()
    {
        var work = Settings.WorkDirOverride = Path.Combine(Root, "werk");
        var system = Path.Combine(DataDir, "system");
        Directory.CreateDirectory(work);
        Directory.CreateDirectory(system);
        string Empty(string name)
        {
            var path = Path.Combine(Root, "ryujinx", name);
            if (!File.Exists(path))
                File.WriteAllText(path, "");
            return path;
        }
        var (exe, game, update) = (Empty("Ryujinx.exe"), Empty("Zelda.nsp"), Empty("Zelda update 1.9.0.nsp"));
        void Once(string path, JsonNode json)
        {
            if (!File.Exists(path))
                File.WriteAllText(path, json.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        }
        const string mine = "00000000000000010000000000000000", ours = "00000000000000020000000000000000";
        Once(Path.Combine(system, "Profiles.json"), new JsonObject
        {
            ["profiles"] = new JsonArray(new JsonObject { ["user_id"] = mine, ["name"] = "RyuPlayer" }, new JsonObject { ["user_id"] = ours, ["name"] = "Zelda co-op" }), ["last_opened"] = mine,
        });
        Once(Path.Combine(DataDir, "Config.json"), new JsonObject
        {
            ["version"] = 73, ["res_scale"] = 1, ["max_anisotropy"] = -1, ["graphics_backend"] = "Vulkan", ["anti_aliasing"] = "None", ["scaling_filter"] = "Bilinear", ["enable_vsync"] = true,
            ["vsync_mode"] = "Switch", ["enable_shader_cache"] = true, ["enable_ptc"] = true, ["enable_low_power_ptc"] = false, ["backend_threading"] = "Auto", ["memory_manager_mode"] = "HostMappedUnchecked",
            ["dram_size"] = "MemoryConfiguration4GiB", ["enable_texture_recompression"] = false, ["enable_macro_hle"] = true, ["input_config"] = new JsonArray(KeyMouse.Layout()),
        });
        if (!File.Exists(Path.Combine(work, "launcher.json")))
            new Settings
            {
                Language = L.Dutch, RyujinxExe = exe, BaseNsp = game, UpdateNsp = update, RyujinxProfile = "Zelda co-op", PlayerNickname = "Link", Host = true, InstalledVersion = "v1.2",
            }.Save();
    }
}
