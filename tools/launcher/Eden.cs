using System.ComponentModel;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;

namespace BotwCoopLauncher;

/// <summary>
/// Prise en charge de l'emulateur Eden (derive de yuzu), a cote de Ryujinx. Constats du 2026-11-16
/// (Eden v0.2.1, essais e1 a e4 et ed1, ed2 du projet) :
/// - Eden est « portable » quand un dossier user\ est a cote de eden.exe, sinon il range tout dans
///   %APPDATA%\eden. Cles : user\keys\prod.keys ; mods : user\load\&lt;titre&gt;\&lt;mod&gt;\exefs, romfs.
/// - Son qt-config.ini peut imposer d'autres dossiers (nand_directory, load_directory...) en chemins absolus.
/// - Lance avec -g sur le jeu de base, il n'applique la mise a jour 1.9.0 que si elle est installee dans
///   sa NAND : sinon le programme 1.0.0 demarre et le mod se coupe (version inconnue).
/// - Il ouvre les fichiers de sa NAND sans partage : un second Eden ne peut pas lire les memes ; le
///   joueur 2 sur ce PC a donc sa propre copie d'Eden et de sa NAND.
/// - Les messages du mod vont dans user\log\eden_log.txt (pas sur la sortie standard).
/// </summary>
static class Eden
{
    public static bool IsEdenExe(string exe) =>
        !string.IsNullOrEmpty(exe) && Path.GetFileName(exe).StartsWith("eden", StringComparison.OrdinalIgnoreCase);

    /// <summary>Dossier de donnees d'Eden pour cet executable.</summary>
    public static string DataDir(string exe)
    {
        var portable = Path.Combine(Path.GetDirectoryName(exe) ?? "", "user");
        if (Directory.Exists(portable))
            return portable;
        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "eden");
    }

    /// <summary>Un dossier de donnees est-il celui d'Eden (et non de Ryujinx) ?</summary>
    public static bool IsEdenDataDir(string dataDir) =>
        Directory.Exists(Path.Combine(dataDir, "nand")) || File.Exists(Path.Combine(dataDir, "config", "qt-config.ini"));

    /// <summary>Dossier impose par qt-config.ini (nand_directory, load_directory...), sinon celui par defaut.</summary>
    public static string ConfiguredDir(string dataDir, string key)
    {
        var cfg = Path.Combine(dataDir, "config", "qt-config.ini");
        if (File.Exists(cfg))
        {
            foreach (var line in File.ReadLines(cfg))
            {
                if (!line.StartsWith(key + "_directory=", StringComparison.Ordinal))
                    continue;
                var value = line[(key.Length + "_directory=".Length)..].Trim();
                if (value.Length > 0)
                    return Path.GetFullPath(value.Replace('/', Path.DirectorySeparatorChar));
            }
        }
        return Path.Combine(dataDir, key);
    }

    public static string KeysFile(string dataDir) => Path.Combine(dataDir, "keys", "prod.keys");

    public static string ModTarget(string dataDir) =>
        Path.Combine(ConfiguredDir(dataDir, "load"), Setup.TitleId.ToUpperInvariant(), "botw-coop");

    public static string LogFile(string dataDir) => Path.Combine(dataDir, "log", "eden_log.txt");

    // ---- Presentation Vulkan « Immediate » le temps d'une partie (option, desactivee par defaut) ----
    // Mesure du 2026-12-05 : Eden passe de 13 a 30 images/s au Domaine Zora avec use_vsync=0 (Immediate).
    // Le reglage de l'utilisateur est garde dans config/qt-config.coop-backup avant le lancement et remis a la
    // fermeture du jeu ; une copie restee apres un arret brutal est remise au lancement suivant.

    static readonly string[] VsyncKeys = { @"use_vsync\default", "use_vsync" };

    static string BackupFile(string dataDir) => Path.Combine(dataDir, "config", "qt-config.coop-backup");

    /// <summary>Remplace (ou ajoute dans [Renderer]) les cles donnees ; valeur null = cle retiree.</summary>
    static List<string> SetRendererKeys(List<string> lines, IReadOnlyDictionary<string, string> values)
    {
        var done = new HashSet<string>();
        var result = new List<string>();
        foreach (var line in lines)
        {
            var key = VsyncKeys.FirstOrDefault(k => line.StartsWith(k + "=", StringComparison.Ordinal));
            if (key != null && values.ContainsKey(key))
            {
                if (values[key] != null && done.Add(key))
                    result.Add($"{key}={values[key]}");
                continue;
            }
            result.Add(line);
        }
        var missing = values.Where(kv => kv.Value != null && !done.Contains(kv.Key)).Select(kv => $"{kv.Key}={kv.Value}").ToList();
        if (missing.Count > 0)
        {
            var section = result.FindIndex(l => l.Trim() == "[Renderer]");
            if (section < 0)
            {
                result.Add("[Renderer]");
                result.AddRange(missing);
            }
            else
            {
                result.InsertRange(section + 1, missing);
            }
        }
        return result;
    }

    public static void ApplyImmediatePresent(string dataDir, Action<string> log)
    {
        var cfg = Path.Combine(dataDir, "config", "qt-config.ini");
        if (!File.Exists(cfg))
        {
            log(L.T("Immediate-presentatie: qt-config.ini ontbreekt, start Eden eerst één keer los. Instelling niet gewijzigd.",
                "Immediate presentation: qt-config.ini is missing, start Eden once on its own first. Setting not changed."));
            return;
        }
        RestorePresent(dataDir, log);
        var lines = File.ReadAllLines(cfg).ToList();
        var backup = VsyncKeys.Select(k =>
        {
            var line = lines.FirstOrDefault(l => l.StartsWith(k + "=", StringComparison.Ordinal));
            return line == null ? $"{k}\t" : $"{k}\t{line[(k.Length + 1)..]}\t1";
        });
        if (!lines.Any(l => l.Trim() == "[Renderer]"))
            backup = backup.Append("[Renderer]\tabsente");
        File.WriteAllLines(BackupFile(dataDir), backup, new UTF8Encoding(false));
        WriteAtomically(cfg, SetRendererKeys(lines, new Dictionary<string, string> { [@"use_vsync\default"] = "false", ["use_vsync"] = "0" }));
        log(L.T("Vulkan Immediate-presentatie voor dit spel; je eigen instelling komt terug als het spel sluit.",
            "Vulkan Immediate presentation for this game; your own setting comes back when the game closes."));
    }

    public static void RestorePresent(string dataDir, Action<string> log)
    {
        var backup = BackupFile(dataDir);
        var cfg = Path.Combine(dataDir, "config", "qt-config.ini");
        if (!File.Exists(backup) || !File.Exists(cfg))
            return;
        var values = new Dictionary<string, string>();
        var sectionAdded = false;
        foreach (var line in File.ReadAllLines(backup))
        {
            var parts = line.Split('\t');
            if (parts.Length >= 2 && VsyncKeys.Contains(parts[0]))
                values[parts[0]] = parts.Length >= 3 ? parts[1] : null;  // sans 3e champ : cle absente a l'origine
            sectionAdded |= parts[0] == "[Renderer]";
        }
        var restored = SetRendererKeys(File.ReadAllLines(cfg).ToList(), values);
        var section = restored.FindIndex(l => l.Trim() == "[Renderer]");
        if (sectionAdded && section >= 0 && (section + 1 == restored.Count || restored[section + 1].TrimStart().StartsWith('[')))
            restored.RemoveAt(section);  // section ajoutee par la pose et restee vide
        WriteAtomically(cfg, restored);
        File.Delete(backup);
        log(L.T("Presentatie-instelling van Eden teruggezet naar de oorspronkelijke waarde.", "Eden's presentation setting restored to its original value."));
    }

    static void WriteAtomically(string path, IEnumerable<string> lines)
    {
        var tmp = path + ".coop-tmp";
        File.WriteAllLines(tmp, lines, new UTF8Encoding(false));
        File.Move(tmp, path, true);
    }

    // ---- Installation d'un NSP (mise a jour, DLC) dans la NAND ----

    /// <summary>Taille signature + bourrage d'un ticket selon son type (switchbrew, « Ticket »).</summary>
    static int SignatureSkip(uint type) => type switch
    {
        0x10000 or 0x10003 => 4 + 0x200 + 0x3C,
        0x10001 or 0x10004 => 4 + 0x100 + 0x3C,
        0x10002 or 0x10005 => 4 + 0x3C + 0x40,
        _ => -1,
    };

    /// <summary>
    /// Copie les NCA d'un NSP dans nand\user\Contents\registered (&lt;NcaId&gt;.nca, metadonnees comprises),
    /// comme l'installation dans la NAND d'Eden, et ajoute a keys\title.keys la cle de titre (chiffree)
    /// des tickets communs qui n'y est pas encore. Rien n'est recopie si deja present. Renvoie le nombre
    /// de fichiers copies. Format PFS0 : switchbrew, « PFS0 ». Meme logique que tools/nsp_extract.py.
    /// </summary>
    public static int InstallNsp(string nsp, string dataDir, Action<string> log)
    {
        var registered = Path.Combine(ConfiguredDir(dataDir, "nand"), "user", "Contents", "registered");
        var titleKeys = Path.Combine(dataDir, "keys", "title.keys");
        Directory.CreateDirectory(registered);
        var known = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (File.Exists(titleKeys))
            foreach (var line in File.ReadLines(titleKeys))
                if (line.Contains('='))
                    known.Add(line.Split('=')[0].Trim());

        using var f = new FileStream(nsp, FileMode.Open, FileAccess.Read, FileShare.Read);
        using var r = new BinaryReader(f);
        if (Encoding.ASCII.GetString(r.ReadBytes(4)) != "PFS0")
            throw new InvalidOperationException(L.T($"{Path.GetFileName(nsp)} is geen NSP.", $"{Path.GetFileName(nsp)} is not an NSP."));
        var count = r.ReadInt32();
        var namesSize = r.ReadInt32();
        r.ReadInt32();
        var table = new (long Off, long Size, int NameOff)[count];
        for (var i = 0; i < count; i++)
        {
            table[i] = (r.ReadInt64(), r.ReadInt64(), r.ReadInt32());
            r.ReadInt32();
        }
        var names = r.ReadBytes(namesSize);
        var dataStart = 16 + 24L * count + namesSize;
        var copied = 0;
        foreach (var (off, size, nameOff) in table)
        {
            var end = Array.IndexOf(names, (byte)0, nameOff);
            var name = Encoding.ASCII.GetString(names, nameOff, (end < 0 ? names.Length : end) - nameOff);
            if (name.EndsWith(".tik", StringComparison.OrdinalIgnoreCase))
            {
                var rights = name[..^4];
                if (known.Contains(rights))
                    continue;
                f.Position = dataStart + off;
                var tik = r.ReadBytes((int)Math.Min(size, 0x1000));
                var skip = SignatureSkip(BitConverter.ToUInt32(tik, 0));
                if (skip < 0 || tik.Length < skip + 0x170)
                    continue;
                if (!Convert.ToHexString(tik, skip + 0x160, 16).Equals(rights, StringComparison.OrdinalIgnoreCase))
                    continue;
                File.AppendAllText(titleKeys, $"{Environment.NewLine}{rights.ToLowerInvariant()}={Convert.ToHexString(tik, skip + 0x40, 16).ToLowerInvariant()}{Environment.NewLine}");
                known.Add(rights);
                log(L.T($"Eden: titelsleutel toegevoegd ({rights[..16]}…).", $"Eden: title key added ({rights[..16]}…)."));
                continue;
            }
            if (!name.EndsWith(".nca", StringComparison.OrdinalIgnoreCase))
                continue;
            var target = Path.Combine(registered, name.Replace(".cnmt.nca", ".nca", StringComparison.OrdinalIgnoreCase));
            if (File.Exists(target) && new FileInfo(target).Length == size)
                continue;
            f.Position = dataStart + off;
            using (var dst = new FileStream(target + ".part", FileMode.Create, FileAccess.Write))
            {
                var buffer = new byte[1 << 22];
                var left = size;
                while (left > 0)
                {
                    var n = f.Read(buffer, 0, (int)Math.Min(left, buffer.Length));
                    if (n <= 0)
                        throw new InvalidOperationException(L.T($"{Path.GetFileName(nsp)} is onvolledig.", $"{Path.GetFileName(nsp)} is incomplete."));
                    dst.Write(buffer, 0, n);
                    left -= n;
                }
            }
            File.Move(target + ".part", target, true);
            copied++;
        }
        return copied;
    }

    // ---- Joueur 2 sur ce PC ----

    /// <summary>Copie d'Eden du joueur 2 (deux fenetres sur ce PC) : Work\joueur2-eden\eden.exe.</summary>
    public static string Player2Dir => Path.Combine(Setup.Work, "joueur2-eden");

    public static string Player2Exe => Path.Combine(Player2Dir, "eden.exe");

    public static string Player2DataDir => Path.Combine(Player2Dir, "user");

}
