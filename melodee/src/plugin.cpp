// CrazyHead para Melodee (MPC Sample) · Sampled Head · instrumento CLAP con pantalla propia (melodee_screen.h).
// 1.0.1 (01-12-2026): la salida se limpia en cada bloque (ruido que crecía sin parar en la MPC al tocar un pad).
// 1.0.0 (01-12-2026): rehecho desde cero y simplificado. Mismo motor que el VST (../vst/Source/core).
//  · El loop suena con su TONO ORIGINAL: el tempo de Melodee solo mueve el patrón («Seguir tempo» apagado por defecto).
//  · Golpes fijos (como en la app): rueda = elegir paso, pulsar = fijar/soltar, SHIFT+rueda = qué trozo suena en ese paso.
//  · 5 páginas de 3 mandos (PATRÓN, TROCEO, SONIDO, EFECTOS, GROOVE) + ARCHIVO.
#include "../vendor/melodee_screen.h"
#include <clap/clap.h>
#include "../../vst/Source/core/CrazyEngine.h"
#include "canvas.h"
#include "cardpaths.h"
#include "wav.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <dirent.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

#define CH_VERSION "1.0.1"

namespace {

std::string gPluginPath;            // lo que llega a clap_entry.init
constexpr double kMaxSeconds = 60;

// ------------------------------------------------------------------------------------------------ parámetros
enum Pid { DENS, RATCH, SYNC, CHOPS, SENS, BARS, TUNE, FILT, VOL, RAND, DELAY, REVERB, SWING, HUM, FOLLOW, NPARAM };
struct Def { const char* name; const char* label; double min, max, def; bool stepped; };
const Def kDefs[NPARAM] = {
    { "Golpes", "GOLPES", 0, 100, 60, true },
    { "Repeticiones", "REPETIC.", 0, 100, 15, true },
    { "Síncopa", "SÍNCOPA", 0, 100, 40, true },
    { "Trozos", "TROZOS", 0, 4, 0, true },              // auto, 4, 8, 12, 16
    { "Sensibilidad", "SENSIB.", 0, 100, 55, true },
    { "Compases del loop", "COMPASES", 1, 8, 2, true },
    { "Tono", "TONO", -12, 12, 0, true },
    { "Filtro", "FILTRO", 0, 100, 100, true },          // 100 = abierto
    { "Volumen", "VOLUMEN", 0, 100, 80, true },
    { "Azar", "AZAR FX", 0, 100, 0, true },
    { "Delay", "DELAY", 0, 100, 0, true },
    { "Reverb", "REVERB", 0, 100, 0, true },
    { "Swing", "SWING", 50, 75, 50, true },
    { "Humanizar", "HUMANIZ.", 0, 100, 0, true },
    { "Seguir tempo", "SEGUIR T.", 0, 1, 0, true },
};
const int kChopN[5] = { 0, 4, 8, 12, 16 };

std::string valueText (int id, double v)
{
    char b[48]; const int i = (int) std::lround (v);
    switch (id)
    {
        case CHOPS: return i <= 0 ? "Auto" : std::to_string (kChopN[std::clamp (i, 0, 4)]);
        case BARS: return std::to_string (i) + (i == 1 ? " compás" : " compases");
        case TUNE: std::snprintf (b, sizeof b, "%+d st", i); return i == 0 ? "Original" : b;
        case FILT: return i >= 100 ? "Abierto" : std::to_string (i) + " %";
        case RAND: case DELAY: case REVERB: return i <= 0 ? "No" : std::to_string (i) + " %";
        case SWING: return i <= 50 ? "Recto" : std::to_string (i) + " %";
        case HUM: return i <= 0 ? "No" : std::to_string (i) + " %";
        case FOLLOW: return i ? "Sí (cambia tono)" : "No (tono orig.)";
        default: return std::to_string (i) + " %";
    }
}

// páginas: ARCHIVO y cinco de mandos
enum { PG_FILE, PG_PAT, PG_CHOP, PG_SOUND, PG_FX, PG_GROOVE, NPAGE };
const char* kPageName[NPAGE] = { "ARCHIVO", "PATRÓN", "TROCEO", "SONIDO", "EFECTOS", "GROOVE" };
const int kPageParams[NPAGE][3] = { { -1, -1, -1 }, { DENS, RATCH, SYNC }, { CHOPS, SENS, BARS }, { TUNE, FILT, VOL }, { RAND, DELAY, REVERB }, { SWING, HUM, FOLLOW } };

// colores de CrazyHead (los del VST)
namespace col {
constexpr uint32_t bg = 0x170a38, panel = 0x24104f, panel2 = 0x331a6b, line = 0x4a2896, text = 0xfff4e0, muted = 0xb9a3e8, accent = 0xffd028,
                   pink = 0xff3d7a, dark = 0x0e0524;
inline uint32_t chop (int k) { static const uint32_t p[] = { 0xffd028, 0xff8a00, 0xff3d7a, 0xb57bff, 0xff5a2a, 0xffb83d, 0xff7ad9, 0x8a5cff }; return p[k & 7]; }
}

std::string lower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }
bool endsWav (const std::string& n) { const auto l = lower (n); return l.size() > 4 && (l.compare (l.size() - 4, 4, ".wav") == 0 || (l.size() > 5 && l.compare (l.size() - 5, 5, ".wave") == 0)); }
std::string baseName (const std::string& p) { const auto k = p.find_last_of ('/'); return k == std::string::npos ? p : p.substr (k + 1); }

// ------------------------------------------------------------------------------------------------ el plugin
struct Entry { std::string name, path; int kind; };   // kind: 0 carpeta, 1 wav, 2 atrás, 3 inicio, 4 atajo

struct Plug
{
    clap_plugin plugin {};
    const clap_host* host = nullptr;
    const melodee_screen_host_t* screenHost = nullptr;
    const melodee_screen_host_2_t* screenHost2 = nullptr;
    const clap_host_params* hostParams = nullptr;

    std::atomic<double> val[NPARAM];
    ch::Engine engine;
    double sr = 48000;

    // tarjeta y registro
    card::Info cardInfo;
    std::string logPath;

    // audio fuente (solo el hilo de trabajo y el de la pantalla, con srcMx)
    std::mutex srcMx;
    std::vector<float> srcL, srcR; double srcSr = 0;
    std::string path, name;                    // archivo cargado
    std::vector<double> markers;
    std::vector<float> peaks;                  // 300 columnas, para dibujar
    std::vector<std::shared_ptr<const ch::Loop>> keepAlive;   // los loops viejos se liberan aquí, nunca en el hilo de audio
    int usedChops = -1, usedSens = -1;

    // paso del loop al hilo de audio
    std::mutex loopMx; std::shared_ptr<const ch::Loop> pendingLoop; std::atomic<bool> hasPending { false };
    std::atomic<int> nseg { 0 };

    // órdenes al hilo de audio
    std::atomic<int> pinsUI[16];
    std::atomic<uint32_t> cmdSeed { 0 };       // !=0: semilla nueva (MUTE)
    std::atomic<uint32_t> cmdDice { 0 };       // !=0: dado (ERASE)
    std::atomic<uint32_t> seedShown { 1 };
    std::atomic<bool> playing { false };
    std::atomic<double> bpmNow { 120 };
    std::atomic<int> stepNow { -1 };

    // hilo de trabajo
    std::thread worker; std::mutex jobMx; std::condition_variable jobCv; bool quit = false;
    struct Job { std::string path; std::vector<double> markers; bool keep = false; uint32_t seed = 0; std::vector<int> pins; };
    std::unique_ptr<Job> job;
    std::atomic<bool> busy { false };
    std::atomic<bool> rescanWanted { false };

    // pantalla (solo el hilo de la pantalla)
    int page = PG_FILE, sel = 0;
    std::vector<Entry> list; int listSel = 0, listTop = 0; std::string folder; bool home = true;
    std::string lastFolder;
    std::string message; uint64_t messageUntil = 0;
    std::mutex msgMx; std::string workerMsg;   // mensajes del hilo de trabajo
    uint64_t lastSig = 0;

    Plug() { for (int i = 0; i < NPARAM; ++i) val[i].store (kDefs[i].def); for (auto& p : pinsUI) p.store (-1); }

    double v (int i) const { return val[i].load (std::memory_order_relaxed); }
    void setVal (int i, double x) { val[i].store (std::clamp (kDefs[i].stepped ? std::round (x) : x, kDefs[i].min, kDefs[i].max)); }

    void log (const std::string& s)
    {
        if (logPath.empty()) return;
        struct stat st; if (stat (logPath.c_str(), &st) == 0 && st.st_size > 200000) std::remove (logPath.c_str());
        if (FILE* f = std::fopen (logPath.c_str(), "a"))
        {
            char t[32]; const std::time_t now = std::time (nullptr); std::strftime (t, sizeof t, "%Y-%m-%d %H:%M:%S", std::localtime (&now));
            std::fprintf (f, "%s · %s\n", t, s.c_str()); std::fclose (f);
        }
    }
    void say (const std::string& s) { std::lock_guard<std::mutex> l (msgMx); workerMsg = s; }
    void redraw (uint32_t flags = 0) { if (screenHost2) screenHost2->redraw (host, flags); else if (screenHost) screenHost->redraw (host, flags); }

    // ---------------------------------------------------------------- hilo de trabajo: cargar y trocear
    void post (std::unique_ptr<Job> j) { { std::lock_guard<std::mutex> l (jobMx); job = std::move (j); } jobCv.notify_one(); }

    void work()
    {
        for (;;)
        {
            std::unique_ptr<Job> j;
            {
                std::unique_lock<std::mutex> l (jobMx);
                jobCv.wait_for (l, std::chrono::milliseconds (40), [this] { return quit || job != nullptr; });
                if (quit) return;
                j = std::move (job);
            }
            if (j) { busy = true; redraw(); doLoad (*j); busy = false; redraw(); continue; }
            // ¿han cambiado Trozos o Sensibilidad (mando o automatización)?
            const int c = (int) std::lround (v (CHOPS)), s = (int) std::lround (v (SENS));
            bool have; { std::lock_guard<std::mutex> l (srcMx); have = ! srcL.empty(); }
            if (have && (c != usedChops || (c == 0 && s != usedSens))) { rechop(); redraw(); }
        }
    }

    void doLoad (Job& j)
    {
        wav::Audio a;
        const std::string err = wav::read (j.path, a, kMaxSeconds);
        if (! err.empty()) { say ("No se pudo cargar: " + err); log ("no cargado: " + j.path + " · " + err); return; }
        {
            std::lock_guard<std::mutex> l (srcMx);
            srcL = std::move (a.L); srcR = std::move (a.R); srcSr = a.sr; path = j.path; name = baseName (j.path);
        }
        if (j.keep && ! j.markers.empty()) { std::lock_guard<std::mutex> l (srcMx); markers = j.markers; usedChops = (int) std::lround (v (CHOPS)); usedSens = (int) std::lround (v (SENS)); }
        else
        {
            // compases del loop: el número (1, 2, 4 u 8) que da un tempo entre 70 y 160 más cercano al de Melodee
            const double dur = (double) srcL.size() / srcSr, bpm = bpmNow.load();
            int best = 2; double bestD = 1e9;
            for (int b : { 1, 2, 4, 8 })
            {
                const double t = b * 240.0 / dur; double d = std::fabs (t - bpm);
                if (t < 70 || t > 160) d += 1000;
                if (d < bestD) { bestD = d; best = b; }
            }
            setVal (BARS, best); rescanWanted = true; if (host) host->request_callback (host);
            computeMarkers();
        }
        for (int k = 0; k < 16; ++k) pinsUI[k].store (k < (int) j.pins.size() ? j.pins[(size_t) k] : -1);
        if (j.seed) cmdSeed.store (j.seed);
        publish();
        say (a.cut ? "Cargado (recortado a 60 s)" : "Cargado: " + baseName (j.path));
        log ("cargado: " + j.path + " · " + std::to_string ((int) srcSr) + " Hz · " + std::to_string (markers.size()) + " trozos" + (a.cut ? " · recortado a 60 s" : ""));
    }

    void computeMarkers()   // con srcMx sin tomar; solo desde el hilo de trabajo
    {
        std::lock_guard<std::mutex> l (srcMx);
        const int c = (int) std::lround (v (CHOPS)), s = (int) std::lround (v (SENS));
        const double dur = (double) srcL.size() / srcSr;
        markers = c <= 0 ? ch::autoChop (srcL.data(), srcR.data(), srcL.size(), srcSr, s, 70, 16) : ch::gridChop (dur, kChopN[std::clamp (c, 0, 4)]);
        if (markers.empty()) markers.push_back (0.0);
        usedChops = c; usedSens = s;
    }
    void rechop()
    {
        computeMarkers();
        for (auto& p : pinsUI) if (p.load() >= (int) markers.size()) p.store (-1);
        publish();
    }
    void publish()
    {
        std::shared_ptr<const ch::Loop> lp;
        {
            std::lock_guard<std::mutex> l (srcMx);
            if (srcL.size() < 64) return;
            lp = ch::Loop::make (srcL.data(), srcR.data(), srcL.size(), srcSr, markers);
            // picos para la pantalla
            peaks.assign (300, 0.0f);
            const size_t n = srcL.size();
            for (size_t i = 0; i < n; ++i) { float& p = peaks[i * 300 / n]; p = std::max (p, std::fabs (srcL[i] + srcR[i]) * .5f); }
            float mx = .001f; for (float p : peaks) mx = std::max (mx, p);
            for (float& p : peaks) p /= mx;
        }
        nseg.store (lp->nseg);
        keepAlive.push_back (lp); if (keepAlive.size() > 4) keepAlive.erase (keepAlive.begin());
        { std::lock_guard<std::mutex> l (loopMx); pendingLoop = lp; hasPending.store (true); }
        redraw (MELODEE_SCREEN_RUN);
    }

    // ---------------------------------------------------------------- audio
    ch::Params snapshot (double bpm) const
    {
        ch::Params q;
        q.dens = (int) v (DENS); q.ratch = (int) v (RATCH); q.sync = (int) v (SYNC);
        q.loopBars = (int) v (BARS); q.tune = (int) v (TUNE);
        q.flOn = v (FILT) < 99.5; q.flF = (int) v (FILT); q.flType = 0;
        q.vol = v (VOL);
        q.rOn = v (RAND) > .5; q.rProb = (int) v (RAND);
        q.dlOn = v (DELAY) > .5; q.dlMix = (int) v (DELAY);
        q.rv = (int) v (REVERB);
        q.swing = (int) v (SWING); q.hum = (int) v (HUM); q.follow = v (FOLLOW) > .5;
        q.bpm = bpm;
        return q;
    }
    bool tpPlaying = false; double tpBpm = 120, tpPpq = 0; bool tpHave = false;
    void transport (const clap_event_transport* t)
    {
        if (! t) return;
        tpHave = true;
        tpPlaying = (t->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
        if (t->flags & CLAP_TRANSPORT_HAS_TEMPO) tpBpm = t->tempo;
        if (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) tpPpq = (double) t->song_pos_beats / (double) CLAP_BEATTIME_FACTOR;
    }
    void param (const clap_event_param_value* e) { if (e->param_id < (clap_id) NPARAM) setVal ((int) e->param_id, e->value); }

    clap_process_status process (const clap_process* pr)
    {
        transport (pr->transport);
        const uint32_t n = pr->frames_count;
        const auto* in = pr->in_events;
        const uint32_t ne = in ? in->size (in) : 0;
        // primero transporte y parámetros (vienen al principio del bloque)
        for (uint32_t i = 0; i < ne; ++i)
        {
            const auto* h = in->get (in, i);
            if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
            if (h->type == CLAP_EVENT_TRANSPORT) transport ((const clap_event_transport*) h);
            else if (h->type == CLAP_EVENT_PARAM_VALUE) param ((const clap_event_param_value*) h);
        }
        double bpm = tpBpm; if (! (bpm >= 20 && bpm <= 400)) bpm = 120;
        playing.store (tpPlaying); bpmNow.store (bpm);

        if (hasPending.load())
        {
            std::unique_lock<std::mutex> l (loopMx, std::try_to_lock);
            if (l.owns_lock()) { engine.setLoop (pendingLoop); hasPending.store (false); }
        }
        engine.setParams (snapshot (bpm));
        for (int k = 0; k < 16; ++k) { const int want = pinsUI[k].load(); if (want != engine.pin (k)) engine.setPin (k, want); }
        if (const uint32_t s = cmdSeed.exchange (0)) { engine.regenerate (true, s); seedShown.store (engine.seed()); }
        if (const uint32_t s = cmdDice.exchange (0)) engine.doDice (s * 2654435761u + 7u);

        for (uint32_t i = 0; i < ne; ++i)
        {
            const auto* h = in->get (in, i);
            if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
            const int at = (int) std::min<uint32_t> (h->time, n ? n - 1 : 0);
            if (h->type == CLAP_EVENT_NOTE_ON) { const auto* e = (const clap_event_note*) h; engine.noteOn (at, e->key, (float) e->velocity); }
            else if (h->type == CLAP_EVENT_MIDI)
            {
                const auto* e = (const clap_event_midi*) h;
                if ((e->data[0] & 0xf0) == 0x90 && e->data[2] > 0) engine.noteOn (at, e->data[1], e->data[2] / 127.0f);
            }
        }
        if (pr->audio_outputs_count < 1 || ! pr->audio_outputs[0].data32) return CLAP_PROCESS_ERROR;
        float* L = pr->audio_outputs[0].data32[0];
        float* R = pr->audio_outputs[0].channel_count > 1 ? pr->audio_outputs[0].data32[1] : nullptr;
        // 1.0.1: el motor SUMA en la salida (en el VST JUCE la limpia antes). Melodee no la limpia entre bloques: sin esto, al tocar
        // un pad el sonido se acumulaba en un ruido que crecía sin parar hasta quitar el plugin.
        std::fill (L, L + n, 0.0f); if (R) std::fill (R, R + n, 0.0f);
        if (R) engine.process (L, R, (int) n, tpPlaying, tpPpq);
        else
        {
            float tmp[1024]; std::fill (tmp, tmp + 1024, 0.0f);
            for (uint32_t o = 0; o < n; o += 1024) { const int m = (int) std::min<uint32_t> (1024, n - o); std::fill (tmp, tmp + m, 0.0f); engine.process (L + o, tmp, m, tpPlaying, tpPpq + o / sr * bpm / 60.0); for (int i = 0; i < m; ++i) L[o + i] = (L[o + i] + tmp[i]) * .5f; }
        }
        // paso actual para la pantalla
        const int st = tpPlaying ? engine.currentStep() : -1;
        if (st != stepNow.load()) { stepNow.store (st); redraw(); }
        if (tpPlaying && ! pr->transport) tpPpq += n / sr * bpm / 60.0;   // por si el anfitrión no manda transporte en cada bloque
        return CLAP_PROCESS_CONTINUE;
    }

    // ---------------------------------------------------------------- navegador
    void openHome()
    {
        home = true; folder.clear(); list.clear();
        list.push_back ({ "Tarjeta SD (todo)", cardInfo.root, 4 });
        list.push_back ({ "Melodee · Samples", cardInfo.root + "/Melodee/Samples", 4 });
        if (! lastFolder.empty()) list.push_back ({ "Última carpeta", lastFolder, 4 });
        listSel = std::min (listSel, (int) list.size() - 1); listTop = 0;
    }
    void openFolder (const std::string& dir)
    {
        DIR* d = opendir (dir.c_str());
        if (! d) { message = "No se puede abrir: " + dir; messageUntil = nowMs() + 4000; log ("carpeta no abre: " + dir); return; }
        std::vector<Entry> dirs, files;
        while (dirent* e = readdir (d))
        {
            const std::string n = e->d_name;
            if (n.empty() || n[0] == '.' || dirs.size() + files.size() > 800) continue;
            const std::string full = (dir == "/" ? "" : dir) + "/" + n;
            struct stat st; if (stat (full.c_str(), &st) != 0) continue;
            if (S_ISDIR (st.st_mode)) dirs.push_back ({ n, full, 0 });
            else if (S_ISREG (st.st_mode) && endsWav (n)) files.push_back ({ n, full, 1 });
        }
        closedir (d);
        auto by = [] (const Entry& a, const Entry& b) { return lower (a.name) < lower (b.name); };
        std::sort (dirs.begin(), dirs.end(), by); std::sort (files.begin(), files.end(), by);
        home = false; folder = dir; list.clear();
        list.push_back ({ "‹ Atrás", card::dirOf (dir), 2 });
        list.push_back ({ "Inicio", "", 3 });
        list.insert (list.end(), dirs.begin(), dirs.end()); list.insert (list.end(), files.begin(), files.end());
        listSel = list.size() > 2 ? 2 : 0; listTop = 0;
    }
    void pick()
    {
        if (list.empty()) return;
        const Entry e = list[(size_t) listSel];
        if (e.kind == 3) { openHome(); return; }
        if (e.kind == 2) { if (folder == cardInfo.root || folder == "/") openHome(); else openFolder (e.path); return; }
        if (e.kind == 0 || e.kind == 4) { openFolder (e.path); return; }
        auto j = std::make_unique<Job>(); j->path = e.path; post (std::move (j));
        lastFolder = folder; page = PG_PAT;
    }

    static uint64_t nowMs() { return (uint64_t) std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now().time_since_epoch()).count(); }

    // ---------------------------------------------------------------- entradas de la pantalla
    bool input (const melodee_screen_input_t* in)
    {
        const bool shift = in->shift != 0;
        switch (in->kind)
        {
            case MELODEE_SCREEN_STEP:
                page = (page + in->value + NPAGE) % NPAGE;
                if (page == PG_FILE && list.empty()) openHome();
                return true;
            case MELODEE_SCREEN_MUTE:
                cmdSeed.store (((uint32_t) std::rand() & 0x3fffffff) | 1u); flash ("Patrón nuevo (los fijos se quedan)"); redraw (MELODEE_SCREEN_RUN); return true;
            case MELODEE_SCREEN_ERASE:
                cmdDice.store (((uint32_t) std::rand() & 0x3fffffff) | 1u); flash ("Dado: variación del patrón"); redraw (MELODEE_SCREEN_RUN); return true;
            case MELODEE_SCREEN_WHEEL:
                if (page == PG_FILE)
                {
                    if (list.empty()) openHome();
                    listSel = std::clamp (listSel + in->value, 0, (int) list.size() - 1); return true;
                }
                if (shift) { shiftPin (in->value); return true; }
                sel = ((sel + in->value) % 16 + 16) % 16; return true;
            case MELODEE_SCREEN_PUSH:
                if (page == PG_FILE) { if (list.empty()) openHome(); else pick(); return true; }
                if (shift) { for (auto& p : pinsUI) p.store (-1); flash ("Todos los golpes sueltos"); redraw (MELODEE_SCREEN_RUN); return true; }
                togglePin(); return true;
            default: return false;
        }
    }
    void flash (const std::string& s) { message = s; messageUntil = nowMs() + 2500; }
    int chopAt (int step) const { const int d = engine.displayStep (step); return d; }
    void togglePin()
    {
        const int ns = nseg.load();
        if (ns <= 0) { flash ("Primero carga un loop (página ARCHIVO)"); return; }
        if (pinsUI[sel].load() >= 0) { pinsUI[sel].store (-1); flash ("Paso " + std::to_string (sel + 1) + " suelto"); }
        else
        {
            int c = chopAt (sel); if (c < 0 || c >= ns) c = sel % ns;
            pinsUI[sel].store (c); flash ("Paso " + std::to_string (sel + 1) + " fijo: trozo " + std::to_string (c + 1) + " (SHIFT+rueda cambia)");
        }
        redraw (MELODEE_SCREEN_RUN);
    }
    void shiftPin (int d)
    {
        const int ns = nseg.load(); if (ns <= 0) return;
        int c = pinsUI[sel].load();
        if (c < 0) { c = chopAt (sel); if (c < 0 || c >= ns) c = 0; else c = ((c + d) % ns + ns) % ns; }
        else c = ((c + d) % ns + ns) % ns;
        pinsUI[sel].store (c); flash ("Paso " + std::to_string (sel + 1) + " fijo: trozo " + std::to_string (c + 1));
        redraw (MELODEE_SCREEN_RUN);
    }

    // ---------------------------------------------------------------- dibujo
    void knob (Canvas& g, int cx, int cy, int id, int16_t pot, bool live)
    {
        const float r = 15, a0 = -2.36f, a1 = 2.36f;
        const double t = (v (id) - kDefs[id].min) / (kDefs[id].max - kDefs[id].min);
        const float at = a0 + (a1 - a0) * (float) t;
        g.disc ((float) cx, (float) cy, r - 3, col::panel2);
        g.arc ((float) cx, (float) cy, r, 4, a0, a1, col::line);
        g.arc ((float) cx, (float) cy, r, 4, a0, at, col::accent);
        g.line (cx + std::sin (at) * 3, cy - std::cos (at) * 3, cx + std::sin (at) * (r - 5), cy - std::cos (at) * (r - 5), col::text, 2.2f);
        if (pot >= 0 && ! live)
        {
            const float p = a0 + (a1 - a0) * (pot / 127.0f);
            g.disc (cx + std::sin (p) * (r + 6), cy - std::cos (p) * (r + 6), 3, col::text);
            g.disc (cx + std::sin (p) * (r + 6), cy - std::cos (p) * (r + 6), 1.5f, col::bg);
        }
        g.textC (f10, cx, cy + r + 3, kDefs[id].label, col::muted);
        g.textC (f10, cx, cy + r + 16, valueText (id, v (id)), col::accent);
    }

    bool draw (const melodee_screen_frame_t* fr)
    {
        // ¿cambió algo?
        { std::lock_guard<std::mutex> l (msgMx); if (! workerMsg.empty()) { message = workerMsg; messageUntil = nowMs() + 3000; workerMsg.clear(); } }
        const uint64_t tnow = nowMs();
        const bool msg = tnow < messageUntil;
        uint64_t sig = 1469598103934665603ull;
        auto mixh = [&] (uint64_t x) { sig = (sig ^ x) * 1099511628211ull; };
        mixh ((uint64_t) page); mixh ((uint64_t) sel); mixh ((uint64_t) stepNow.load() + 7); mixh ((uint64_t) listSel); mixh (list.size()); mixh (msg);
        mixh (std::hash<std::string>() (message)); mixh ((uint64_t) busy.load()); mixh ((uint64_t) nseg.load()); mixh (seedShown.load());
        mixh ((uint64_t) (bpmNow.load() * 10)); mixh ((uint64_t) playing.load()); mixh (fr->colour); mixh (fr->area); mixh (fr->height);
        for (int i = 0; i < NPARAM; ++i) mixh ((uint64_t) (v (i) * 100 + 100000));
        for (int k = 0; k < 16; ++k) { mixh ((uint64_t) (pinsUI[k].load() + 3)); mixh ((uint64_t) (engine.displayStep (k) + 3)); }
        for (int k = 0; k < 3; ++k) { mixh ((uint64_t) (fr->pots[k] + 5)); mixh (fr->pots_live[k]); }
        { std::lock_guard<std::mutex> l (srcMx); mixh (std::hash<std::string>() (name)); mixh (markers.size()); }
        if (! fr->redraw_all && sig == lastSig) return false;
        lastSig = sig;

        Canvas g { fr->pixels, (int) fr->width, (int) fr->height, (int) fr->stride };
        g.fill (0, 0, g.w, g.h, col::bg);
        const bool strip = fr->area == MELODEE_SCREEN_STRIP;

        // cabecera
        g.text (f20, 9, 3, "CRAZYHEAD", col::pink);
        g.text (f20, 8, 2, "CRAZYHEAD", col::text);
        char b[64]; std::snprintf (b, sizeof b, "%.0f BPM", bpmNow.load());
        g.textR (f13, g.w - 8, 6, b, col::muted);
        g.disc ((float) (g.w - 8 - Canvas::width (f13, b) - 10), 14, 4, playing.load() ? 0x3ddc84 : col::line);

        std::string nm; std::vector<double> mk; std::vector<float> pk; double dur = 0;
        { std::lock_guard<std::mutex> l (srcMx); nm = name; mk = markers; pk = peaks; dur = srcSr > 0 ? srcL.size() / srcSr : 0; }

        if (page == PG_FILE && ! strip) { drawBrowser (g, msg); return true; }

        // nombre y trozos
        g.text (f10, 8, 28, Canvas::fit (f10, nm.empty() ? "Sin loop · − / + hasta ARCHIVO" : nm, 220), nm.empty() ? col::accent : col::muted);
        if (! mk.empty()) g.textR (f10, g.w - 8, 28, std::to_string (mk.size()) + " trozos · " + std::to_string ((int) std::lround (v (BARS))) + " comp.", col::muted);

        // onda con los trozos
        const int wy = 44, wh = strip ? 34 : 44;
        g.rrect (8, wy, 304, wh, 5, col::dark);
        if (! pk.empty() && dur > 0)
        {
            for (int x = 0; x < 300; ++x)
            {
                const double t = (x + .5) / 300 * dur;
                int k = 0; while (k + 1 < (int) mk.size() && mk[(size_t) k + 1] <= t) ++k;
                const int hh = std::max (1, (int) (pk[(size_t) x] * (wh / 2 - 3)));
                g.fill (10 + x, wy + wh / 2 - hh, 1, hh * 2, col::chop (k));
            }
            for (size_t k = 0; k < mk.size(); ++k)
            {
                const int x = 10 + (int) (mk[k] / dur * 300);
                g.fill (x, wy, 1, wh, col::text);
                if (! strip) g.text (f10, x + 2, wy + 1, std::to_string (k + 1), col::text);
            }
        }
        if (busy.load()) g.textC (f13, 160, wy + wh / 2 - 8, "Cargando…", col::accent);

        // 16 pasos
        const int sy = wy + wh + 6, cw = 19, chh = strip ? 20 : 26;
        const int cur = stepNow.load();
        for (int i = 0; i < 16; ++i)
        {
            const int x = 8 + i * cw, d = engine.displayStep (i), pin = pinsUI[i].load();
            const int c = pin >= 0 ? pin : d;
            g.rrect (x, sy, cw - 2, chh, 3, c >= 0 ? Canvas::mix (col::panel, col::chop (c), pin >= 0 ? 255 : 120) : col::panel);
            if (c >= 0) g.textC (f10, x + (cw - 2) / 2, sy + chh / 2 - 7, std::to_string (c + 1), pin >= 0 ? col::dark : col::text);
            if (pin >= 0) { g.frame (x, sy, cw - 2, chh, col::text, 2); g.fill (x + cw - 8, sy + 2, 4, 4, col::dark); }
            if (cur >= 0 && cur % 16 == i) g.frame (x - 1, sy - 1, cw, chh + 2, 0x3ddc84, 2);
            if (i == sel && page != PG_FILE) g.fill (x, sy + chh + 2, cw - 2, 3, col::accent);
            if (i % 4 == 0) g.fill (x, sy - 3, 2, 2, col::muted);
        }
        if (strip) return true;

        // página y mandos
        const int py = sy + chh + 8;
        std::string title = std::string ("‹  ") + kPageName[page] + "  ›";
        if (msg) g.textC (f10, 160, py + 1, Canvas::fit (f10, message, 304), col::accent);
        else g.textC (f13, 160, py, title, col::text);
        for (int k = 0; k < NPAGE; ++k) g.disc (160 - (NPAGE - 1) * 5 + k * 10.f, (float) py + 19, 2, k == page ? col::accent : col::line);
        const int ky = py + 42;
        for (int k = 0; k < 3; ++k) { const int id = kPageParams[page][k]; if (id >= 0) knob (g, 54 + 106 * k, ky, id, fr->pots[k], fr->pots_live[k] != 0); }
        return true;
    }

    void drawBrowser (Canvas& g, bool msg)
    {
        if (list.empty()) openHome();
        g.text (f13, 8, 27, home ? "ARCHIVO · INICIO" : "ARCHIVO", col::accent);
        if (! home) g.text (f10, 8, 44, Canvas::fit (f10, folder, 304), col::muted);
        else g.text (f10, 8, 44, Canvas::fit (f10, "Tarjeta: " + cardInfo.root, 304), col::muted);
        const int rows = 8, rh = 17, y0 = 60;
        if (listSel < listTop) listTop = listSel;
        if (listSel >= listTop + rows) listTop = listSel - rows + 1;
        for (int r = 0; r < rows && listTop + r < (int) list.size(); ++r)
        {
            const Entry& e = list[(size_t) (listTop + r)];
            const int y = y0 + r * rh; const bool on = listTop + r == listSel;
            if (on) g.rrect (6, y, 308, rh - 1, 4, col::panel2);
            const uint32_t c = e.kind == 1 ? col::text : (e.kind == 0 || e.kind == 4 ? col::accent : col::muted);
            std::string label = e.kind == 0 ? e.name + "/" : e.name;
            g.text (f10, 14, y + 2, Canvas::fit (f10, label, 290), on ? (e.kind == 1 ? col::accent : col::text) : c);
        }
        if (list.size() <= 2 && ! home) g.text (f10, 14, y0 + 2 * rh + 2, "Aquí no hay .wav ni carpetas", col::muted);
        if (list.size() > (size_t) rows) { const int th = rows * rh; const int bh = std::max (8, th * rows / (int) list.size()); g.fill (316, y0 + (th - bh) * listTop / std::max (1, (int) list.size() - rows), 2, bh, col::muted); }
        if (msg) g.textC (f10, 160, 200, Canvas::fit (f10, message, 304), col::accent);
        else if (busy.load()) g.textC (f10, 160, 200, "Cargando…", col::accent);
        else g.textC (f10, 160, 200, "RUEDA elegir · PULSAR abrir · − / + páginas", col::muted);
    }

    // ---------------------------------------------------------------- estado
    std::string save()
    {
        std::string s = "CHM1\n";
        { std::lock_guard<std::mutex> l (srcMx); s += "path=" + path + "\nmarkers=";
          for (size_t i = 0; i < markers.size(); ++i) { char b[32]; std::snprintf (b, sizeof b, "%s%.6f", i ? "," : "", markers[i]); s += b; } }
        s += "\nfolder=" + lastFolder + "\npins=";
        for (int k = 0; k < 16; ++k) s += (k ? "," : "") + std::to_string (pinsUI[k].load());
        s += "\nseed=" + std::to_string (seedShown.load()) + "\n";
        for (int i = 0; i < NPARAM; ++i) { char b[64]; std::snprintf (b, sizeof b, "p%d=%.6f\n", i, v (i)); s += b; }
        return s;
    }
    bool load (const std::string& s)
    {
        if (s.compare (0, 5, "CHM1\n") != 0) return false;
        auto j = std::make_unique<Job>(); j->keep = true;
        size_t p = 5;
        while (p < s.size())
        {
            size_t e = s.find ('\n', p); if (e == std::string::npos) e = s.size();
            const std::string line = s.substr (p, e - p); p = e + 1;
            const auto eq = line.find ('='); if (eq == std::string::npos) continue;
            const std::string k = line.substr (0, eq), x = line.substr (eq + 1);
            auto nums = [] (const std::string& t) { std::vector<double> r; size_t q = 0; while (q < t.size()) { size_t c = t.find (',', q); if (c == std::string::npos) c = t.size(); if (c > q) r.push_back (std::atof (t.substr (q, c - q).c_str())); q = c + 1; } return r; };
            if (k == "path") j->path = x;
            else if (k == "markers") j->markers = nums (x);
            else if (k == "folder") lastFolder = x;
            else if (k == "pins") for (double d : nums (x)) j->pins.push_back ((int) d);
            else if (k == "seed") j->seed = (uint32_t) std::strtoul (x.c_str(), nullptr, 10);
            else if (k.size() > 1 && k[0] == 'p') { const int i = std::atoi (k.c_str() + 1); if (i >= 0 && i < NPARAM) setVal (i, std::atof (x.c_str())); }
        }
        for (int k = 0; k < 16; ++k) pinsUI[k].store (k < (int) j->pins.size() ? j->pins[(size_t) k] : -1);
        if (j->seed) cmdSeed.store (j->seed);
        if (! j->path.empty()) { page = PG_PAT; post (std::move (j)); }
        if (hostParams) hostParams->rescan (host, CLAP_PARAM_RESCAN_VALUES);
        return true;
    }
};

Plug& of (const clap_plugin* p) { return *static_cast<Plug*> (p->plugin_data); }
Plug& of (const void* p) { return of (static_cast<const clap_plugin*> (p)); }

// ------------------------------------------------------------------------------------------------ CLAP
uint32_t pCount (const clap_plugin*) { return NPARAM; }
bool pInfo (const clap_plugin*, uint32_t i, clap_param_info* info)
{
    if (i >= (uint32_t) NPARAM) return false;
    *info = {}; info->id = i;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | (kDefs[i].stepped ? CLAP_PARAM_IS_STEPPED : 0);
    std::snprintf (info->name, sizeof info->name, "%s", kDefs[i].name);
    std::snprintf (info->module, sizeof info->module, "%s", "");
    info->min_value = kDefs[i].min; info->max_value = kDefs[i].max; info->default_value = kDefs[i].def;
    return true;
}
bool pValue (const clap_plugin* p, clap_id id, double* out) { if (id >= (clap_id) NPARAM) return false; *out = of (p).v ((int) id); return true; }
bool pToText (const clap_plugin*, clap_id id, double v, char* out, uint32_t n) { if (id >= (clap_id) NPARAM) return false; std::snprintf (out, n, "%s", valueText ((int) id, v).c_str()); return true; }
bool pFromText (const clap_plugin*, clap_id, const char* t, double* out) { *out = std::atof (t); return true; }
void pFlush (const clap_plugin* p, const clap_input_events* in, const clap_output_events*)
{
    for (uint32_t i = 0, n = in ? in->size (in) : 0; i < n; ++i)
    {
        const auto* h = in->get (in, i);
        if (h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_VALUE) of (p).param ((const clap_event_param_value*) h);
    }
}
const clap_plugin_params kParams { pCount, pInfo, pValue, pToText, pFromText, pFlush };

uint32_t apCount (const clap_plugin*, bool input) { return input ? 0 : 1; }
bool apInfo (const clap_plugin*, uint32_t i, bool input, clap_audio_port_info* info)
{
    if (input || i) return false;
    *info = {}; info->id = 0; std::snprintf (info->name, sizeof info->name, "Salida");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN; info->channel_count = 2; info->port_type = CLAP_PORT_STEREO; info->in_place_pair = CLAP_INVALID_ID;
    return true;
}
const clap_plugin_audio_ports kPorts { apCount, apInfo };

uint32_t npCount (const clap_plugin*, bool input) { return input ? 1 : 0; }
bool npInfo (const clap_plugin*, uint32_t i, bool input, clap_note_port_info* info)
{
    if (! input || i) return false;
    *info = {}; info->id = 0; std::snprintf (info->name, sizeof info->name, "Pads");
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    return true;
}
const clap_plugin_note_ports kNotePorts { npCount, npInfo };

bool stSave (const clap_plugin* p, const clap_ostream* out)
{
    const std::string s = of (p).save();
    size_t done = 0;
    while (done < s.size()) { const int64_t w = out->write (out, s.data() + done, s.size() - done); if (w <= 0) return false; done += (size_t) w; }
    return true;
}
bool stLoad (const clap_plugin* p, const clap_istream* in)
{
    std::string s; char b[4096];
    for (;;) { const int64_t r = in->read (in, b, sizeof b); if (r < 0) return false; if (r == 0) break; s.append (b, (size_t) r); if (s.size() > 1 << 20) return false; }
    return of (p).load (s);
}
const clap_plugin_state kState { stSave, stLoad };

bool scDraw (const void* p, const melodee_screen_frame_t* f) { return of (p).draw (f); }
bool scInput (const void* p, const melodee_screen_input_t* in) { return of (p).input (in); }
void scControls (const void* p, uint32_t ids[3])
{
    const auto& s = of (p);
    for (int k = 0; k < 3; ++k) { const int id = kPageParams[s.page][k]; ids[k] = id >= 0 ? (uint32_t) id : MELODEE_SCREEN_NO_CONTROL; }
}
const melodee_screen_t kScreen { scDraw, scInput, scControls };

const void* getExt (const clap_plugin*, const char* id)
{
    if (! std::strcmp (id, CLAP_EXT_PARAMS)) return &kParams;
    if (! std::strcmp (id, CLAP_EXT_AUDIO_PORTS)) return &kPorts;
    if (! std::strcmp (id, CLAP_EXT_NOTE_PORTS)) return &kNotePorts;
    if (! std::strcmp (id, CLAP_EXT_STATE)) return &kState;
    if (! std::strcmp (id, MELODEE_SCREEN_CLAP)) return &kScreen;
    return nullptr;
}

const char* kFeatures[] { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SAMPLER, CLAP_PLUGIN_FEATURE_DRUM_MACHINE, CLAP_PLUGIN_FEATURE_STEREO, nullptr };
const clap_plugin_descriptor kDesc { CLAP_VERSION_INIT, "com.sampledhead.crazyhead", "CrazyHead", "Sampled Head", "https://sampledhead-dot.github.io/SH-apps/",
                                     "", "", CH_VERSION, "Trocea un loop y lo toca al azar al tempo de Melodee, con golpes fijos", kFeatures };

const clap_plugin* create (const clap_plugin_factory*, const clap_host* host, const char* id)
{
    if (std::strcmp (id, kDesc.id)) return nullptr;
    auto* s = new Plug; s->host = host;
    auto& p = s->plugin; p.desc = &kDesc; p.plugin_data = s;
    p.init = [] (const clap_plugin* p) {
        auto& s = of (p);
        s.screenHost2 = (const melodee_screen_host_2_t*) s.host->get_extension (s.host, MELODEE_SCREEN_CLAP_HOST_2);
        s.screenHost = (const melodee_screen_host_t*) s.host->get_extension (s.host, MELODEE_SCREEN_CLAP_HOST);
        s.hostParams = (const clap_host_params*) s.host->get_extension (s.host, CLAP_EXT_PARAMS);
        if (s.screenHost2) s.screenHost2->keys (s.host, MELODEE_SCREEN_KEY_MUTE | MELODEE_SCREEN_KEY_ERASE);
        s.cardInfo = card::find (gPluginPath);
        std::string logDir = card::isDir (s.cardInfo.pluginDir) ? s.cardInfo.pluginDir : "/tmp";
        s.logPath = logDir + "/registro.txt";
        s.log ("CrazyHead " CH_VERSION " · plugin: " + gPluginPath + " · tarjeta: " + s.cardInfo.root + " (" + s.cardInfo.how + ") · samples: "
               + (card::isDir (s.cardInfo.root + "/Melodee/Samples") ? "sí" : "no"));
        std::srand ((unsigned) std::time (nullptr) ^ (unsigned) (uintptr_t) &s);
        s.cmdSeed.store (((uint32_t) std::rand() & 0x3fffffff) | 1u);
        s.worker = std::thread ([&s] { s.work(); });
        return true;
    };
    p.destroy = [] (const clap_plugin* p) {
        auto* s = &of (p);
        { std::lock_guard<std::mutex> l (s->jobMx); s->quit = true; } s->jobCv.notify_one();
        if (s->worker.joinable()) s->worker.join();
        delete s;
    };
    p.activate = [] (const clap_plugin* p, double rate, uint32_t, uint32_t) {
        auto& s = of (p); s.sr = rate; s.engine.prepare (rate);
        if (! s.keepAlive.empty()) { std::lock_guard<std::mutex> l (s.loopMx); s.pendingLoop = s.keepAlive.back(); s.hasPending = true; }
        s.cmdSeed.store (s.seedShown.load() | 1u);
        return true;
    };
    p.deactivate = [] (const clap_plugin*) {};
    p.start_processing = [] (const clap_plugin*) { return true; };
    p.stop_processing = [] (const clap_plugin*) {};
    p.reset = [] (const clap_plugin*) {};
    p.process = [] (const clap_plugin* p, const clap_process* pr) { return of (p).process (pr); };
    p.get_extension = getExt;
    p.on_main_thread = [] (const clap_plugin* p) {
        auto& s = of (p);
        if (s.rescanWanted.exchange (false) && s.hostParams) s.hostParams->rescan (s.host, CLAP_PARAM_RESCAN_VALUES);
    };
    return &p;
}
uint32_t fCount (const clap_plugin_factory*) { return 1; }
const clap_plugin_descriptor* fDesc (const clap_plugin_factory*, uint32_t i) { return i ? nullptr : &kDesc; }
const clap_plugin_factory kFactory { fCount, fDesc, create };

} // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry {
    CLAP_VERSION_INIT,
    [] (const char* path) { gPluginPath = path ? path : ""; return true; },
    [] () {},
    [] (const char* id) -> const void* { return ! std::strcmp (id, CLAP_PLUGIN_FACTORY_ID) ? &kFactory : nullptr; },
};
