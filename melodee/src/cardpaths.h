// Dónde está la tarjeta SD. Melodee no carga el plugin desde la tarjeta: lo copia a /run/melodee-plugins/stage/<n>/
// (la tarjeta no deja ejecutar) y enlaza ahí las carpetas que hay junto al .clap. Por eso el plugin lleva Datos/:
// siempre hay un enlace que apunta a su carpeta real en la tarjeta.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace card
{
struct Info { std::string root, pluginDir, how; };

inline std::string dirOf (const std::string& p) { const auto k = p.find_last_of ('/'); return k == std::string::npos ? "." : (k == 0 ? "/" : p.substr (0, k)); }
inline bool isDir (const std::string& p) { struct stat s; return ! p.empty() && stat (p.c_str(), &s) == 0 && S_ISDIR (s.st_mode); }

inline bool fromMelodeePath (const std::string& p, Info& out, const char* how, bool pluginDirIsParent)
{
    const auto k = p.find ("/Melodee/Plugins/");
    if (k == std::string::npos) return false;
    out.root = k == 0 ? "/" : p.substr (0, k);
    out.pluginDir = pluginDirIsParent ? dirOf (p) : p;
    out.how = how;
    return true;
}

inline Info find (const std::string& clapPath)
{
    Info r;
    if (const char* own = std::getenv ("SH_CARD")) { r.root = own; r.pluginDir = r.root + "/Melodee/Plugins/CrazyHead"; r.how = "SH_CARD (pruebas)"; return r; }
    // 1. la ruta del .clap (si Melodee algún día lo carga desde la tarjeta)
    if (fromMelodeePath (clapPath, r, "ruta del plugin", true)) return r;
    // 2. un enlace junto al .clap (Datos/ → <tarjeta>/Melodee/Plugins/CrazyHead/Datos)
    const std::string dir = dirOf (clapPath);
    if (DIR* d = opendir (dir.c_str()))
    {
        while (dirent* e = readdir (d))
        {
            if (e->d_name[0] == '.') continue;
            const std::string full = dir + "/" + e->d_name;
            char buf[4096]; const ssize_t n = readlink (full.c_str(), buf, sizeof (buf) - 1);
            if (n <= 0) continue;
            buf[n] = 0; std::string target = buf;
            if (target[0] != '/') target = dir + "/" + target;
            if (fromMelodeePath (target, r, "enlace junto al plugin", true)) { closedir (d); return r; }
        }
        closedir (d);
    }
    // 3. el primer montaje bajo /media/ (como hace Melodee)
    if (FILE* m = std::fopen ("/proc/mounts", "r"))
    {
        char dev[512], mp[1024];
        while (std::fscanf (m, "%511s %1023s %*[^\n]", dev, mp) == 2)
            if (! std::strncmp (mp, "/media/", 7)) { r.root = mp; r.how = "primer montaje en /media"; break; }
        std::fclose (m);
        if (! r.root.empty()) { r.pluginDir = r.root + "/Melodee/Plugins/CrazyHead"; return r; }
    }
    // 4. lo de siempre
    r.root = "/media/card"; r.pluginDir = r.root + "/Melodee/Plugins/CrazyHead"; r.how = "ruta por defecto";
    return r;
}
}
