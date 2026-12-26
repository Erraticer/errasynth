// Build with the verified relative SHA256 list embedded under the name "sessions".
using System;
using System.IO;
using System.Text;
using System.Reflection;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using System.Collections.Generic;

class AddSessions
{
    static string Library()
    {
        string settings = Environment.GetEnvironmentVariable("ERRA_SYNTH_SETTINGS_DIR");
        if (String.IsNullOrEmpty(settings))
            settings = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "ErraSynth");
        string config = Path.Combine(settings, "settings.json");
        object value = null;
        if (File.Exists(config))
            new JavaScriptSerializer().Deserialize<Dictionary<string,object>>(File.ReadAllText(config)).TryGetValue("contentDir", out value);
        string root = value as string;
        if (String.IsNullOrEmpty(root)) root = Environment.GetEnvironmentVariable("ERRA_SYNTH_CONTENT_DIR");
        // Match erraSynthContentDir: only create one missing level.
        // A stale preference falls back to Documents, not the environment.
        if (String.IsNullOrEmpty(root) || !Path.IsPathRooted(root) || Path.GetPathRoot(root).Length < 3 ||
            (!Directory.Exists(root) && !Directory.Exists(Path.GetDirectoryName(Path.GetFullPath(root).TrimEnd('\\', '/')))))
        {
            string docs = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
            if (String.IsNullOrEmpty(docs)) throw new IOException();
            root = Path.Combine(docs, "ErraSynth");
        }
        return Path.GetFullPath(root);
    }

    static int Main(string[] args)
    {
        bool quiet = args.Length == 1 && args[0] == "--quiet";
        try
        {
            if (new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator))
                throw new InvalidOperationException("Please run without elevation.");
            string root = Library();
            var files = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
            using (var reader = new StreamReader(Assembly.GetExecutingAssembly().GetManifestResourceStream("sessions")))
            {
                string line;
                while ((line = reader.ReadLine()) != null)
                {
                    string key = line.Substring(66);
                    if (!key.StartsWith("Presets/ErraSynth Sessions/", StringComparison.Ordinal) ||
                        !key.EndsWith(".errasynth", StringComparison.Ordinal) || key.Contains("..") ||
                        key.Contains(":") || key.Contains("\\")) throw new InvalidDataException();
                    files.Add(key, line.Substring(0, 64));
                }
            }
#if SESSIONS_BUILD
            const int expected = SessionsBuild.Count;
#else
            const int expected = 420; // Previous verified build recipe only.
#endif
            if (files.Count != expected) throw new InvalidDataException();
            int added = 0;
            using (var sha = SHA256.Create())
            foreach (var item in files)
            {
                string dst = Path.Combine(root, item.Key);
                if (File.Exists(dst)) continue;
                byte[] data = File.ReadAllBytes(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, item.Key));
                string digest = BitConverter.ToString(sha.ComputeHash(data)).Replace("-", "");
                if (!digest.Equals(item.Value, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException();
                Directory.CreateDirectory(Path.GetDirectoryName(dst));
                string temp = Path.Combine(Path.GetDirectoryName(dst), Guid.NewGuid().ToString("N") + ".tmp");
                bool created = false;
                try
                {
                    using (var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                    {
                        created = true;
                        stream.Write(data, 0, data.Length);
                    }
                    File.Move(temp, dst);
                    created = false;
                    added++;
                }
                finally
                {
                    if (created) File.Delete(temp);
                }
            }
            if (!quiet) MessageBox.Show("Added " + added + ". Kept " + (files.Count - added) + ".\n" + root, "ErraSynth Sessions");
            return 0;
        }
        catch (Exception error)
        {
            if (!quiet) MessageBox.Show(error.Message, "ErraSynth Sessions");
            return 1;
        }
    }
}
