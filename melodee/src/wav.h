// Lector de WAV propio (sin dependencias): PCM 8/16/24/32, float 32/64 y WAVE_FORMAT_EXTENSIBLE. Usa los dos primeros canales.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace wav
{
struct Audio { std::vector<float> L, R; double sr = 0; bool cut = false; };

inline uint32_t u32 (const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t) p[3] << 24); }
inline uint16_t u16 (const uint8_t* p) { return (uint16_t) (p[0] | (p[1] << 8)); }

// Devuelve "" si va bien; si no, el motivo en castellano.
inline std::string read (const std::string& path, Audio& out, double maxSeconds)
{
    FILE* f = std::fopen (path.c_str(), "rb");
    if (! f) return "No se puede abrir el archivo";
    struct Closer { FILE* f; ~Closer() { std::fclose (f); } } closer { f };
    uint8_t h[12];
    if (std::fread (h, 1, 12, f) != 12 || std::memcmp (h, "RIFF", 4) || std::memcmp (h + 8, "WAVE", 4)) return "No es un WAV (RIFF/WAVE)";
    int fmt = 0, ch = 0, bits = 0; uint32_t rate = 0; bool haveFmt = false;
    for (;;)
    {
        uint8_t c[8];
        if (std::fread (c, 1, 8, f) != 8) return haveFmt ? "El WAV no tiene datos de audio" : "WAV sin cabecera fmt";
        const uint32_t len = u32 (c + 4);
        if (! std::memcmp (c, "fmt ", 4))
        {
            std::vector<uint8_t> b (len < 16 ? 16 : len);
            if (std::fread (b.data(), 1, len, f) != len) return "Cabecera fmt incompleta";
            fmt = u16 (&b[0]); ch = u16 (&b[2]); rate = u32 (&b[4]); bits = u16 (&b[14]);
            if (fmt == 0xFFFE && len >= 26) fmt = u16 (&b[24]);
            haveFmt = true;
            if (len & 1) std::fseek (f, 1, SEEK_CUR);
        }
        else if (! std::memcmp (c, "data", 4))
        {
            if (! haveFmt) return "WAV sin cabecera fmt";
            if (fmt != 1 && fmt != 3) return "Formato WAV no admitido (comprimido). Usa PCM o float";
            if (ch < 1 || rate < 8000 || rate > 384000) return "WAV con canales o frecuencia no válidos";
            if (! ((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && (bits == 32 || bits == 64))))
                return "Profundidad de bits no admitida";
            const int bps = bits / 8, frame = bps * ch;
            size_t frames = len / (uint32_t) frame;
            if (len == 0 || len == 0xFFFFFFFFu) { long here = std::ftell (f); std::fseek (f, 0, SEEK_END); frames = (size_t) (std::ftell (f) - here) / (size_t) frame; std::fseek (f, here, SEEK_SET); }
            const size_t maxF = (size_t) (maxSeconds * rate);
            if (frames > maxF) { frames = maxF; out.cut = true; }
            if (frames < 64) return "El audio está vacío o es demasiado corto";
            out.sr = rate; out.L.resize (frames); out.R.resize (frames);
            std::vector<uint8_t> buf ((size_t) frame * 4096);
            size_t done = 0;
            while (done < frames)
            {
                const size_t want = std::min<size_t> (4096, frames - done);
                const size_t got = std::fread (buf.data(), (size_t) frame, want, f);
                for (size_t i = 0; i < got; ++i)
                    for (int k = 0; k < 2; ++k)
                    {
                        const uint8_t* p = &buf[i * (size_t) frame + (size_t) (std::min (k, ch - 1) * bps)];
                        float v = 0;
                        if (fmt == 3) { if (bits == 32) { float x; std::memcpy (&x, p, 4); v = x; } else { double x; std::memcpy (&x, p, 8); v = (float) x; } }
                        else if (bits == 8) v = (p[0] - 128) / 128.0f;
                        else if (bits == 16) v = (int16_t) u16 (p) / 32768.0f;
                        else if (bits == 24) v = (float) ((int32_t) ((uint32_t) p[0] << 8 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 24) >> 8) / 8388608.0f;
                        else v = (float) ((int32_t) u32 (p) / 2147483648.0);
                        if (! (v == v)) v = 0;
                        (k ? out.R : out.L)[done + i] = v;
                    }
                done += got;
                if (got < want) break;
            }
            if (done < 64) return "El archivo está cortado (sin datos)";
            out.L.resize (done); out.R.resize (done);
            return "";
        }
        else std::fseek (f, (long) (len + (len & 1)), SEEK_CUR);
    }
}
}
