using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace BotwCoopLauncher;

/// <summary>
/// Infinite Durability (wapens, bogen en schilden gaan nooit kapot) aan of uit zetten in Ryujinx.
/// Maakt de pchtxt-mod aan als hij er nog niet is en zet hem aan/uit in games\&lt;titel&gt;\mods.json.
/// Raakt geen opslagbestanden aan.
/// </summary>
static class Durability
{
    public const string Folder = "Infinite Durability (alle wapens, bogen, schilden)";
    const string FileName = "infinite_durability_190.pchtxt";
    const string Patch =
        "@nsobid-CD57B23FA4BBAD65803D9788C01821EE\n" +
        "# Zelda BotW 1.9.0 - Infinite Durability\n" +
        "@flag offset_shift 0x100\n" +
        "@enabled\n" +
        "007B09F0 00008052\n" +
        "@stop\n";

    public static void Apply(Settings s, string dataDir, Action<string> log)
    {
        try
        {
            if (string.IsNullOrEmpty(dataDir)) return;
            var modDir = Path.Combine(dataDir, "mods", "contents", Setup.TitleId, Folder);
            var exefs = Path.Combine(modDir, "exefs");
            var file = Path.Combine(exefs, FileName);
            if (s.InfiniteDurability && !File.Exists(file))
            {
                Directory.CreateDirectory(exefs);
                File.WriteAllText(file, Patch, new UTF8Encoding(false));
                log?.Invoke(L.T("Infinite Durability-mod geïnstalleerd.", "Infinite Durability mod installed."));
            }

            var gameDir = Path.Combine(dataDir, "games", Setup.TitleId);
            var json = Path.Combine(gameDir, "mods.json");
            JsonObject root = null;
            if (File.Exists(json))
            {
                try { root = JsonNode.Parse(File.ReadAllText(json)) as JsonObject; } catch { root = null; }
            }
            if (root == null)
            {
                if (!s.InfiniteDurability) return; // niets om uit te zetten
                root = new JsonObject();
            }
            if (root["mods"] is not JsonArray mods) { mods = new JsonArray(); root["mods"] = mods; }

            JsonObject entry = null;
            foreach (var m in mods)
            {
                if (m is not JsonObject o) continue;
                var name = o["name"]?.GetValue<string>() ?? "";
                var path = o["path"]?.GetValue<string>() ?? "";
                if (name.Equals(Folder, StringComparison.OrdinalIgnoreCase) ||
                    path.TrimEnd('\\', '/').EndsWith(Folder, StringComparison.OrdinalIgnoreCase))
                { entry = o; break; }
            }
            if (entry == null)
            {
                if (!s.InfiniteDurability && !Directory.Exists(modDir)) return;
                entry = new JsonObject { ["name"] = Folder, ["path"] = modDir, ["enabled"] = s.InfiniteDurability };
                mods.Add(entry);
            }
            else if (entry["enabled"]?.GetValue<bool>() == s.InfiniteDurability)
            {
                return; // staat al goed
            }
            entry["enabled"] = s.InfiniteDurability;

            Directory.CreateDirectory(gameDir);
            var text = root.ToJsonString(new JsonSerializerOptions { WriteIndented = true });
            var tmp = json + ".tmp";
            File.WriteAllText(tmp, text, new UTF8Encoding(false));
            File.Move(tmp, json, true);
            log?.Invoke(s.InfiniteDurability
                ? L.T("Infinite Durability staat AAN (wapens gaan niet kapot).", "Infinite Durability is ON (weapons do not break).")
                : L.T("Infinite Durability staat UIT (wapens gaan gewoon kapot).", "Infinite Durability is OFF (weapons break as usual)."));
        }
        catch (Exception e)
        {
            log?.Invoke(L.T("Infinite Durability niet aangepast: ", "Infinite Durability not changed: ") + e.Message);
        }
    }
}
