// Anfitrión de prueba (x86): simula Melodee (copia a stage con enlace Datos/, transporte, pantalla, pads) y comprueba el plugin.
// Uso: host <ruta .clap en stage> <carpeta de salida>
#include "../vendor/melodee_screen.h"
#include <clap/clap.h>
#include <dlfcn.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

static int fails = 0;
#define CHECK(c, msg) do { if (c) std::printf ("  ok: %s\n", msg); else { std::printf ("  FALLO: %s\n", msg); ++fails; } } while (0)

static std::atomic<int> redraws { 0 }, keysSet { -1 }, callbacks { 0 };
static void hRedraw (const void*, uint32_t) { ++redraws; }
static void hKeys (const void*, uint32_t k) { keysSet = (int) k; }
static const melodee_screen_host_2_t screenHost2 { hRedraw, hKeys };
static const melodee_screen_host_t screenHost { hRedraw };
static void hRescan (const clap_host*, clap_param_rescan_flags) {}
static void hClear (const clap_host*, clap_id, clap_param_clear_flags) {}
static void hFlush (const clap_host*) {}
static const clap_host_params hostParams { hRescan, hClear, hFlush };

static clap_host host {
    CLAP_VERSION_INIT, nullptr, "test", "sh", "", "1",
    [] (const clap_host*, const char* id) -> const void* {
        if (! std::strcmp (id, MELODEE_SCREEN_CLAP_HOST_2)) return &screenHost2;
        if (! std::strcmp (id, MELODEE_SCREEN_CLAP_HOST)) return &screenHost;
        if (! std::strcmp (id, CLAP_EXT_PARAMS)) return &hostParams;
        return nullptr; },
    [] (const clap_host*) {}, [] (const clap_host*) {}, [] (const clap_host*) { ++callbacks; } };

// eventos
struct Evs { std::vector<std::vector<uint8_t>> e; };
static uint32_t evSize (const clap_input_events* l) { return (uint32_t) ((Evs*) l->ctx)->e.size(); }
static const clap_event_header* evGet (const clap_input_events* l, uint32_t i) { return (const clap_event_header*) ((Evs*) l->ctx)->e[i].data(); }
template <class T> void add (Evs& ev, const T& t) { std::vector<uint8_t> b (sizeof (T)); std::memcpy (b.data(), &t, sizeof (T)); ev.e.push_back (b); }

struct Run
{
    const clap_plugin* p; double sr = 48000; double ppq = 0; bool playing = false; double bpm = 90;
    std::vector<float> outL, outR;
    void block (uint32_t n, Evs& ev)
    {
        clap_event_transport t {}; t.header = { sizeof t, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
        t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | (playing ? CLAP_TRANSPORT_IS_PLAYING : 0u);
        t.tempo = bpm; t.song_pos_beats = (clap_beattime) std::llround (ppq * CLAP_BEATTIME_FACTOR);
        Evs all; add (all, t); for (auto& x : ev.e) all.e.push_back (x);
        clap_input_events in { &all, evSize, evGet };
        clap_output_events out { nullptr, [] (const clap_output_events*, const clap_event_header*) { return true; } };
        // como Melodee: el mismo búfer de un bloque a otro, sin limpiar (con basura al principio)
        static std::vector<float> L, R; if (L.size() < n) { L.assign (n, .3f); R.assign (n, -.3f); }
        float* ch[2] = { L.data(), R.data() };
        clap_audio_buffer ob {}; ob.data32 = ch; ob.channel_count = 2;
        clap_process pr {}; pr.steady_time = -1; pr.frames_count = n; pr.audio_outputs = &ob; pr.audio_outputs_count = 1; pr.in_events = &in; pr.out_events = &out;
        p->process (p, &pr);
        outL.insert (outL.end(), L.begin(), L.begin() + n); outR.insert (outR.end(), R.begin(), R.begin() + n);
        if (playing) ppq += n / sr * bpm / 60.0;
    }
    void seconds (double s) { Evs none; for (int i = 0; i < (int) (s * sr / 512); ++i) block (512, none); }
};

static void writeWav (const std::string& f, const std::vector<float>& L, const std::vector<float>& R, int sr)
{
    FILE* o = std::fopen (f.c_str(), "wb"); const uint32_t n = (uint32_t) L.size(), data = n * 4;
    auto u32 = [&] (uint32_t v) { std::fwrite (&v, 4, 1, o); }; auto u16 = [&] (uint16_t v) { std::fwrite (&v, 2, 1, o); };
    std::fwrite ("RIFF", 1, 4, o); u32 (36 + data); std::fwrite ("WAVEfmt ", 1, 8, o); u32 (16); u16 (1); u16 (2); u32 ((uint32_t) sr); u32 ((uint32_t) sr * 4); u16 (4); u16 (16);
    std::fwrite ("data", 1, 4, o); u32 (data);
    for (uint32_t i = 0; i < n; ++i) { int16_t a = (int16_t) std::lround (std::max (-1.f, std::min (1.f, L[i])) * 32767), b = (int16_t) std::lround (std::max (-1.f, std::min (1.f, R[i])) * 32767); u16 ((uint16_t) a); u16 ((uint16_t) b); }
    std::fclose (o);
}

int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    const std::string clap = argv[1], outDir = argv[2];
    void* lib = dlopen (clap.c_str(), RTLD_NOW);
    if (! lib) { std::printf ("dlopen: %s\n", dlerror()); return 1; }
    auto* entry = (const clap_plugin_entry*) dlsym (lib, "clap_entry");
    CHECK (entry && entry->init (clap.c_str()), "clap_entry e init");
    auto* fac = (const clap_plugin_factory*) entry->get_factory (CLAP_PLUGIN_FACTORY_ID);
    const clap_plugin* p = fac->create_plugin (fac, &host, fac->get_plugin_descriptor (fac, 0)->id);
    CHECK (p && p->init (p), "crear e iniciar");
    CHECK (keysSet == (MELODEE_SCREEN_KEY_MUTE | MELODEE_SCREEN_KEY_ERASE), "pide MUTE y ERASE para su página");
    p->activate (p, 48000, 32, 4096); p->start_processing (p);
    auto* scr = (const melodee_screen_t*) p->get_extension (p, MELODEE_SCREEN_CLAP);
    auto* st = (const clap_plugin_state*) p->get_extension (p, CLAP_EXT_STATE);
    auto* prm = (const clap_plugin_params*) p->get_extension (p, CLAP_EXT_PARAMS);
    auto* np = (const clap_plugin_note_ports*) p->get_extension (p, CLAP_EXT_NOTE_PORTS);
    CHECK (scr && st && prm && np && np->count (p, true) == 1, "extensiones: pantalla, estado, parámetros, notas");
    double fv = -1; prm->get_value (p, 20, &fv);
    CHECK (fv == 0, "«Seguir tempo» apagado por defecto (tono original)");

    std::vector<uint32_t> px (320 * 218);
    int shot = 0;
    auto draw = [&] (const char* name) {
        melodee_screen_frame_t f {}; f.pixels = px.data(); f.width = 320; f.height = 218; f.stride = 320; f.area = MELODEE_SCREEN_PAGE; f.redraw_all = 1; f.colour = 0xff8800;
        f.pots[0] = 40; f.pots[1] = -1; f.pots[2] = 100; f.pots_live[0] = 1;
        const auto t0 = std::chrono::steady_clock::now();
        scr->draw (p, &f);
        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        char fn[512]; std::snprintf (fn, sizeof fn, "%s/pantalla-%02d-%s.ppm", outDir.c_str(), ++shot, name);
        FILE* o = std::fopen (fn, "wb"); std::fprintf (o, "P6 320 218 255\n");
        for (uint32_t c : px) { uint8_t b[3] = { (uint8_t) (c >> 16), (uint8_t) (c >> 8), (uint8_t) c }; std::fwrite (b, 1, 3, o); }
        std::fclose (o);
        return ms;
    };
    auto in = [&] (uint32_t kind, int v, bool shift = false) { melodee_screen_input_t i { kind, v, shift ? 1u : 0u }; return scr->input (p, &i); };

    Run run { p };
    run.seconds (.2);
    double ms = draw ("inicio");
    std::printf ("  dibujo: %.2f ms\n", ms);
    // ARCHIVO: INICIO → Melodee · Samples → loop.wav
    in (MELODEE_SCREEN_WHEEL, 1); in (MELODEE_SCREEN_PUSH, 0);
    draw ("samples");
    in (MELODEE_SCREEN_WHEEL, 10); // al final (el wav va detrás de las carpetas)
    in (MELODEE_SCREEN_PUSH, 0);
    std::this_thread::sleep_for (std::chrono::milliseconds (600)); run.seconds (.1);
    draw ("cargado");
    uint32_t ids[3]; scr->controls (p, ids);
    CHECK (ids[0] == 0 && ids[1] == 1 && ids[2] == 3, "tras cargar: página PATRÓN (K1 densidad, K2 síncopa, K3 trinados)");
    { clap_param_info inf; prm->get_info (p, 0, &inf); CHECK (! (inf.flags & CLAP_PARAM_IS_STEPPED), "Densidad es continuo (no «por pasos»)"); }
    CHECK (prm->count (p) == 57, "57 parámetros (los 54 del VST + troceo, sensibilidad y trozo fijo)");

    // sonido con el transporte en marcha
    run.outL.clear(); run.outR.clear(); run.playing = true; run.ppq = 0;
    run.seconds (8);
    float pk = 0; double e = 0; for (size_t i = 0; i < run.outL.size(); ++i) { pk = std::max (pk, std::fabs (run.outL[i])); e += run.outL[i] * run.outL[i]; }
    CHECK (e > 1, "suena el patrón con PLAY");
    CHECK (pk < 1.0f, "no pasa de 0 dBFS");
    writeWav (outDir + "/patron-90bpm.wav", run.outL, run.outR, 48000);
    draw ("sonando");

    // fijar golpes: paso 1 y paso 5 (rueda +4), cambiar el trozo del 5 con SHIFT+rueda
    in (MELODEE_SCREEN_STEP, -1);                     // página GOLPES FIJOS
    scr->controls (p, ids); CHECK (ids[0] == 56, "GOLPES FIJOS: K1 = trozo");
    in (MELODEE_SCREEN_PUSH, 0);                      // fija el paso 1
    in (MELODEE_SCREEN_WHEEL, 4); in (MELODEE_SCREEN_PUSH, 0);   // y el 5
    run.seconds (.05);
    { Evs ev; clap_event_param_value pv {}; pv.header = { sizeof pv, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }; pv.param_id = 56; pv.value = 2; pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1; add (ev, pv); run.block (512, ev); }
    run.seconds (.1);
    draw ("fijos");
    // estado
    std::string saved;
    clap_ostream os { &saved, [] (const clap_ostream* s, const void* b, uint64_t n) -> int64_t { ((std::string*) s->ctx)->append ((const char*) b, n); return (int64_t) n; } };
    CHECK (st->save (p, &os), "guardar estado");
    const auto pinsAt = saved.find ("pins=");
    const std::string pins = saved.substr (pinsAt + 5, saved.find ('\n', pinsAt) - pinsAt - 5);
    std::printf ("  pins=%s\n", pins.c_str());
    CHECK (pins[0] != '-', "paso 1 fijo");
    { int k = 0, v5 = -9; size_t q = 0; while (k < 5) { size_t c = pins.find (',', q); if (k == 4) v5 = std::atoi (pins.substr (q, c - q).c_str()); q = c + 1; ++k; } CHECK (v5 == 2, "paso 5 fijo con el trozo 3 (girando K1)"); }
    // MUTE = patrón nuevo, los fijos se quedan
    in (MELODEE_SCREEN_MUTE, 0); run.seconds (.1);
    std::string s2; clap_ostream os2 { &s2, os.write }; st->save (p, &os2);
    CHECK (s2.find ("pins=" + pins) != std::string::npos, "MUTE: patrón nuevo sin perder los fijos");
    CHECK (s2.find ("seed=") != std::string::npos && s2.substr (s2.find ("seed=")) != saved.substr (saved.find ("seed=")), "MUTE cambia la semilla");
    in (MELODEE_SCREEN_ERASE, 0); run.seconds (.1);
    // SHIFT+pulsar: soltar todos
    in (MELODEE_SCREEN_WHEEL, 12); in (MELODEE_SCREEN_PUSH, 0); run.seconds (.1);   // al final de la fila: «soltar todos»
    std::string s3; clap_ostream os3 { &s3, os.write }; st->save (p, &os3);
    CHECK (s3.find ("pins=-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1") != std::string::npos, "«soltar todos» suelta todos los golpes");

    // TONO ORIGINAL: el mismo pad a 90 y a 180 BPM suena igual (el tempo no cambia el tono)
    auto padAt = [&] (double bpm) {
        run.playing = false; run.bpm = bpm; run.seconds (.5); run.outL.clear(); run.outR.clear();
        Evs ev; clap_event_note n {}; n.header = { sizeof n, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0 }; n.key = 36; n.velocity = 1; n.note_id = -1; n.port_index = 0; n.channel = 0;
        add (ev, n); run.block (512, ev); run.seconds (.4); return run.outL; };
    const auto a = padAt (90), b = padAt (180);
    { run.outL.clear(); run.seconds (3); float t = 0; for (size_t i = run.outL.size() - 48000; i < run.outL.size(); ++i) t = std::max (t, std::fabs (run.outL[i]));
      std::printf ("  3 s después del pad (parado): pico %.6f\n", t); CHECK (t < 1e-3, "tras tocar un pad el sonido se apaga (no se acumula)"); }
    double diff = 0, en = 0; for (size_t i = 0; i < std::min (a.size(), b.size()); ++i) { diff += std::fabs (a[i] - b[i]); en += std::fabs (a[i]); }
    std::printf ("  pad A01 a 90 y a 180 BPM: diferencia %.5f de %.2f\n", diff, en);
    CHECK (en > 1 && diff < en * 1e-4, "pad A01: mismo tono a 90 y a 180 BPM");
    // con «Seguir tempo» encendido sí cambia (para comprobar la prueba)
    { Evs ev; clap_event_param_value pv {}; pv.header = { sizeof pv, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }; pv.param_id = 20; pv.value = 1; pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1; add (ev, pv); run.block (512, ev); }
    const auto c = padAt (180);
    double diff2 = 0; for (size_t i = 0; i < std::min (a.size(), c.size()); ++i) diff2 += std::fabs (a[i] - c[i]);
    CHECK (diff2 > en * .05, "con «Seguir tempo» encendido el tono sí sigue al tempo");

    // páginas
    for (int k = 0; k < 20; ++k) { char nm[16]; std::snprintf (nm, sizeof nm, "pag%02d", k + 1); draw (nm); in (MELODEE_SCREEN_STEP, 1); }
    // RUEDA fuera de GOLPES FIJOS: troceado
    in (MELODEE_SCREEN_STEP, 1); double ch0 = -1; prm->get_value (p, 54, &ch0); in (MELODEE_SCREEN_WHEEL, 1); double ch1 = -1; prm->get_value (p, 54, &ch1);
    CHECK (ch0 == 0 && ch1 == 1, "RUEDA cambia el troceado (Auto → 4)"); in (MELODEE_SCREEN_WHEEL, -1);
    // PULSAR abre el navegador y + lo cierra
    in (MELODEE_SCREEN_PUSH, 0); scr->controls (p, ids); CHECK (ids[0] == MELODEE_SCREEN_NO_CONTROL, "PULSAR abre el navegador"); draw ("navegador"); in (MELODEE_SCREEN_STEP, 1);
    // troceo en 8 iguales por el parámetro (como K1)
    { Evs ev; clap_event_param_value pv {}; pv.header = { sizeof pv, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }; pv.param_id = 54; pv.value = 2; pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1; add (ev, pv); run.block (512, ev); }
    std::this_thread::sleep_for (std::chrono::milliseconds (300)); run.seconds (.1);
    std::string s4; clap_ostream os4 { &s4, os.write }; st->save (p, &os4);
    const auto mk = s4.substr (s4.find ("markers=") + 8, s4.find ('\n', s4.find ("markers=")) - s4.find ("markers=") - 8);
    int cnt = 1; for (char ch : mk) cnt += ch == ',';
    CHECK (cnt == 8, "Trozos = 8 → 8 trozos iguales");
    draw ("troceo-8");

    // estado en un plugin nuevo
    const clap_plugin* q = fac->create_plugin (fac, &host, fac->get_plugin_descriptor (fac, 0)->id);
    q->init (q); q->activate (q, 48000, 32, 4096);
    std::string src = s4; size_t rp = 0;
    clap_istream is { &src, [] (const clap_istream* s, void* b, uint64_t n) -> int64_t { (void) s; return 0; } };
    struct R { std::string* s; size_t* p; } rr { &src, &rp };
    is.ctx = &rr; is.read = [] (const clap_istream* s, void* b, uint64_t n) -> int64_t { auto* r = (R*) s->ctx; const uint64_t m = std::min<uint64_t> (n, r->s->size() - *r->p); std::memcpy (b, r->s->data() + *r->p, m); *r->p += m; return (int64_t) m; };
    auto* st2 = (const clap_plugin_state*) q->get_extension (q, CLAP_EXT_STATE);
    CHECK (st2->load (q, &is), "cargar estado en otro plugin");
    Run run2 { q }; run2.seconds (.1); std::this_thread::sleep_for (std::chrono::milliseconds (500)); run2.seconds (.1);
    std::string s5; clap_ostream os5 { &s5, os.write }; st2->save (q, &os5);
    CHECK (s5.find (s4.substr (s4.find ("path="), s4.find ('\n', s4.find ("path=")) - s4.find ("path="))) != std::string::npos && s5.find ("markers=" + mk) != std::string::npos, "estado: loop y trozos vuelven igual");
    q->deactivate (q); q->destroy (q);

    // Azar FX: cambia el sonido golpe a golpe (mismo patrón)
    auto render = [&] (double rfx) {
        { Evs ev; clap_event_param_value pv {}; pv.header = { sizeof pv, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }; pv.param_id = 39; pv.value = rfx; pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1; add (ev, pv); run.block (512, ev); }
        run.playing = false; run.seconds (1.5); run.playing = true; run.ppq = 0; run.bpm = 100; run.outL.clear(); run.outR.clear(); run.seconds (4.8); return run.outL; };
    const auto dry = render (0), wet = render (1), dry2 = render (0);
    double d1 = 0, d2 = 0, e1 = 0; for (size_t i = 0; i < dry.size(); ++i) { d1 += std::fabs (dry[i] - wet[i]); d2 += std::fabs (dry[i] - dry2[i]); e1 += std::fabs (dry[i]); }
    std::printf ("  azar FX: diferencia %.1f (sin azar entre dos pasadas: %.1f) de %.1f\n", d1, d2, e1);
    CHECK (e1 > 1 && d1 > e1 * .1 && d2 < e1 * .01, "Azar FX cambia el sonido de los golpes");
    writeWav (outDir + "/azar-fx.wav", wet, wet, 48000);
    // CPU
    run.playing = true; run.bpm = 120; run.outL.clear(); run.outR.clear();
    { Evs ev; for (int id : { 39, 33, 37 }) { clap_event_param_value pv {}; pv.header = { sizeof pv, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }; pv.param_id = (clap_id) id; pv.value = 60; pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1; add (ev, pv); } run.block (512, ev); }
    const auto t0 = std::chrono::steady_clock::now(); run.seconds (20);
    const double cpu = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 20 * 100;
    std::printf ("  CPU x86: %.2f %% de un núcleo (azar, delay y reverb encendidos)\n", cpu);
    writeWav (outDir + "/patron-120bpm-fx.wav", run.outL, run.outR, 48000);
    CHECK (redraws > 0, "pide redibujar");

    p->stop_processing (p); p->deactivate (p); p->destroy (p);
    entry->deinit();
    std::printf (fails ? "\n%d FALLOS\n" : "\nTodo correcto\n", fails);
    return fails ? 1 : 0;
}
