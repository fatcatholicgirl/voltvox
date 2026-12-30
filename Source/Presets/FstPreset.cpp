// VoltVox — FL Studio .fst preset reader / writer.
//
// File format (reverse engineered from 13 real FL Studio .fst files):
//
//   "FLhd"  uint32 length (6)   body: { 0x30|0x40, 0x00, xx, 0x00, 0x60, 0x00 }
//   "FLdt"  uint32 length       body: FLP event stream
//
//   Event: 1 byte id, then the payload:
//     id <  64  -> 1 byte payload
//     id < 128  -> 2 byte payload
//     id < 192  -> 4 byte payload
//     id >= 192 -> 7-bit LEB128 varint length, then that many bytes
//
//   Events we understand:
//     0xC7  FL version, 8-bit string ("20.1.1.795\0")
//     0xC9  plugin name.  FL >= 12 writes UTF-16LE + NUL, FL 10 writes an
//           8-bit string + NUL.  Starts a new effect slot.
//     0xCB  state / preset name (same string encoding).  Belongs to the most
//           recent 0xC9 slot; when it appears before any 0xC9 it is a chain name.
//     0xCC  mixer chain (state) name, e.g. "Main vocals".  Appears once, before
//           the first 0xC9 slot.
//     0xD4  52 bytes = 13 int32: legacy parameter block.
//           [0] mixer insert / track id the chain lives on (called "order" in
//               PluginSlot, matches the header comment "mixer insert index as
//               stored by FL"), [1] index of this slot inside the chain,
//           [2] type flags (always 2), [3] always 0, [4] ~320/321/325 (looks
//           like a UI zoom / 100% constant), [5] 0 except one file (17),
//           [9..12] appear to be the effect window position/size on screen
//           (they change with every plugin type).  Nothing in there looks
//           like a 0..1 mix level or pan, so mixLevel/pan stay -1.
//     0xD5  opaque plugin state (nested 4CC chunks for most plugins, the
//           "Fruity Wrapper" blob for wrapped VSTs)
//   Everything else (0x9B, 0x80 = "HQV\0" 4-byte flag, 0x62 = slot index,
//   0x1C, 0x25, 0x9F, 0x5F, 0x95, 0xEC, 0xE1, ...) is skipped.
//
// Fruity Wrapper 0xD5 layout (from 'Lil Tracy Vocal Effects.fst', 'ANGELUS
// SNOWBALL PRESET.fst', 'final mixing no bg noise.fst', ...):
//
//   0    uint32[40] header words (ids 0x1e..0x36, sizes, ...)
//   177  a sequence of length prefixed string records:
//          uint32 id      (51 = 4CC chunk id, 54 = plugin name, 55 = path,
//                          56 = vendor; other values in the messy FL10 files)
//          uint32 strlen
//          uint32 0
//          char   string[strlen]        (no NUL terminator!)
//        The byte right after the string is the low byte of the *next*
//        record's id (0x35..0x38 = '5'..'8'), which is why a naive printable
//        run scan picks up a trailing digit.  FL 10 additionally wrote
//        strlen-1 for one string, so a record's string may be one longer
//        than the declared length when the extra byte is not a digit.
//   after the vendor record: the raw plugin chunk (for Waves: 'GATS'/'LA3M',
//   then a length prefixed XML blob "<PresetChunkXMLTree ...>...</...>").
//
// No exceptions escape any entry point of this file.

#include "FstPreset.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace vv::fst
{
// ---------------------------------------------------------------------------
// little helpers
// ---------------------------------------------------------------------------
namespace
{
inline uint32_t rdU32 (const uint8_t* p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}
inline int32_t rdI32 (const uint8_t* p) { return (int32_t) rdU32 (p); }

inline float rdF32 (const uint8_t* p)
{
    uint32_t u = rdU32 (p);
    float f = 0.0f;
    std::memcpy (&f, &u, 4);
    return f;
}

inline void putU32 (std::vector<uint8_t>& o, uint32_t v)
{
    o.push_back ((uint8_t) (v & 0xff));
    o.push_back ((uint8_t) ((v >> 8) & 0xff));
    o.push_back ((uint8_t) ((v >> 16) & 0xff));
    o.push_back ((uint8_t) ((v >> 24) & 0xff));
}
inline void putI32 (std::vector<uint8_t>& o, int32_t v) { putU32 (o, (uint32_t) v); }

inline double clamp01 (double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }
inline double clampD (double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 7-bit LEB128
bool readVarint (const uint8_t* d, size_t n, size_t& i, uint64_t& out)
{
    out = 0;
    int shift = 0;
    for (int k = 0; k < 10; ++k)
    {
        if (i >= n) return false;
        uint8_t b = d[i++];
        out |= (uint64_t) (b & 0x7f) << shift;
        if (! (b & 0x80)) return true;
        shift += 7;
    }
    return false;
}

void putVarint (std::vector<uint8_t>& o, uint64_t v)
{
    do
    {
        uint8_t b = (uint8_t) (v & 0x7f);
        v >>= 7;
        if (v) b |= 0x80;
        o.push_back (b);
    } while (v);
}

void putEvent (std::vector<uint8_t>& o, uint8_t id, const uint8_t* payload, size_t len)
{
    o.push_back (id);
    putVarint (o, (uint64_t) len);
    if (len) o.insert (o.end(), payload, payload + len);
}

// ---------------------------------------------------------------------------
// string decoding / encoding
// ---------------------------------------------------------------------------
void appendUtf8 (std::string& o, uint32_t cp)
{
    if (cp < 0x80) o.push_back ((char) cp);
    else if (cp < 0x800)
    {
        o.push_back ((char) (0xC0 | (cp >> 6)));
        o.push_back ((char) (0x80 | (cp & 0x3f)));
    }
    else if (cp < 0x10000)
    {
        o.push_back ((char) (0xE0 | (cp >> 12)));
        o.push_back ((char) (0x80 | ((cp >> 6) & 0x3f)));
        o.push_back ((char) (0x80 | (cp & 0x3f)));
    }
    else
    {
        o.push_back ((char) (0xF0 | (cp >> 18)));
        o.push_back ((char) (0x80 | ((cp >> 12) & 0x3f)));
        o.push_back ((char) (0x80 | ((cp >> 6) & 0x3f)));
        o.push_back ((char) (0x80 | (cp & 0x3f)));
    }
}

std::string utf16leToUtf8 (const uint8_t* p, size_t n)
{
    while (n >= 2 && p[n - 2] == 0 && p[n - 1] == 0) n -= 2; // trailing NUL code units
    std::string out;
    for (size_t i = 0; i + 1 < n; i += 2)
    {
        uint32_t cp = (uint32_t) p[i] | ((uint32_t) p[i + 1] << 8);
        if (cp == 0) break;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 3 < n)
        {
            uint32_t lo = (uint32_t) p[i + 2] | ((uint32_t) p[i + 3] << 8);
            if (lo >= 0xDC00 && lo <= 0xDFFF)
            {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        appendUtf8 (out, cp);
    }
    return out;
}

std::vector<uint8_t> utf8ToUtf16le (const std::string& s, bool withNul)
{
    std::vector<uint8_t> out;
    size_t i = 0, n = s.size();
    auto pushUnit = [&out] (uint16_t u)
    {
        out.push_back ((uint8_t) (u & 0xff));
        out.push_back ((uint8_t) (u >> 8));
    };
    while (i < n)
    {
        uint8_t c = (uint8_t) s[i++];
        uint32_t cp = c;
        if (c >= 0xF0 && i + 2 < n)
        {
            cp = ((uint32_t) (c & 0x07) << 18) | ((uint32_t) (s[i] & 0x3f) << 12) | ((uint32_t) (s[i + 1] & 0x3f) << 6) | (uint32_t) (s[i + 2] & 0x3f);
            i += 3;
        }
        else if (c >= 0xE0 && i + 1 < n)
        {
            cp = ((uint32_t) (c & 0x0f) << 12) | ((uint32_t) (s[i] & 0x3f) << 6) | (uint32_t) (s[i + 1] & 0x3f);
            i += 2;
        }
        else if (c >= 0xC0 && i < n)
        {
            cp = ((uint32_t) (c & 0x1f) << 6) | (uint32_t) (s[i] & 0x3f);
            i += 1;
        }
        if (cp >= 0x10000)
        {
            cp -= 0x10000;
            pushUnit ((uint16_t) (0xD800 + (cp >> 10)));
            pushUnit ((uint16_t) (0xDC00 + (cp & 0x3ff)));
        }
        else
        {
            pushUnit ((uint16_t) cp);
        }
    }
    if (withNul) pushUnit (0);
    return out;
}

// Decides between UTF-16LE ("Pitcher\0" = 50 00 69 00 ...) and FL 10's 8-bit
// strings ("Fruity Wrapper\0").  If no odd byte is non-zero the string is
// UTF-16LE, otherwise 8-bit (decoded as latin-1 -> UTF-8).
std::string decodeFstString (const uint8_t* p, size_t n)
{
    if (n == 0) return {};
    size_t nzOdd = 0, nzEven = 0;
    for (size_t i = 0; i < n; ++i)
        if (p[i] != 0) { if (i & 1) ++nzOdd; else ++nzEven; }
    if (n >= 4 && nzOdd == 0 && nzEven > 0) return utf16leToUtf8 (p, n);

    while (n > 0 && p[n - 1] == 0) --n;
    std::string out;
    out.reserve (n);
    for (size_t i = 0; i < n; ++i) appendUtf8 (out, p[i]);
    return out;
}

bool isPrintableAscii (uint8_t c) { return c >= 0x20 && c < 0x7f; }

// ---------------------------------------------------------------------------
// Fruity Wrapper (0xD5) scanner
// ---------------------------------------------------------------------------
struct WrapperString
{
    size_t off = 0;
    size_t len = 0;
};

std::vector<WrapperString> scanWrapperStrings (const uint8_t* b, size_t n)
{
    std::vector<WrapperString> recs;
    size_t i = 0;
    while (i + 12 <= n)
    {
        uint32_t len = rdU32 (b + i);
        uint32_t zero = rdU32 (b + i + 4);
        if (zero == 0 && len >= 3 && len <= 400)
        {
            size_t j = i + 8;
            size_t r = j;
            while (r < n && isPrintableAscii (b[r])) ++r;
            size_t run = r - j;
            // The printable run may be one or two bytes longer than the
            // declared length: the low byte of the next record's id ('5'..'8')
            // follows the string, and FL 10 stored strlen-1 for one string.
            if (run >= len && run <= (size_t) len + 2)
            {
                size_t use = len;
                if (run > len)
                {
                    const uint8_t extra = b[j + len];
                    const bool nextIdByte = (extra >= '0' && extra <= '9');
                    if (! nextIdByte) use = run; // FL 10 off-by-one
                }
                recs.push_back ({ j, use });
                i = j + run;
                continue;
            }
        }
        ++i;
    }
    return recs;
}

WrappedPlugin scanWrapper (const std::vector<uint8_t>& d)
{
    WrappedPlugin w;
    const uint8_t* b = d.data();
    const size_t n = d.size();
    if (n < 16) return w;

    const std::vector<WrapperString> recs = scanWrapperStrings (b, n);
    auto text = [&] (const WrapperString& r) { return std::string ((const char*) b + r.off, r.len); };

    size_t idx = 0;
    if (! recs.empty() && recs[0].len == 4)
    {
        w.chunkName = text (recs[0]); // 'ExTA', 'STAG', 'M3AL', 'lamM'
        idx = 1;
    }
    if (idx < recs.size()) w.pluginName = text (recs[idx++]);

    size_t pathEnd = 0;
    for (size_t k = idx; k < recs.size(); ++k)
    {
        const std::string s = text (recs[k]);
        if (s.find ('\\') != std::string::npos || s.find (':') != std::string::npos)
        {
            w.originalPath = s;
            pathEnd = recs[k].off + recs[k].len;
            if (k + 1 < recs.size()) w.vendor = text (recs[k + 1]);
            break;
        }
    }

    // FL 10 wrote the vendor record with a slightly different header, so when
    // the record scan found nothing after the path fall back to the next
    // printable run (the vendor string) within 400 bytes of the path.
    if (! w.originalPath.empty() && w.vendor.empty() && pathEnd > 0)
    {
        const size_t limit = std::min (n, pathEnd + 400);
        for (size_t k = pathEnd; k + 4 <= limit; ++k)
        {
            if (! isPrintableAscii (b[k]) || (k > pathEnd && isPrintableAscii (b[k - 1]))) continue;
            size_t e = k;
            while (e < n && isPrintableAscii (b[e])) ++e;
            if (e - k >= 4)
            {
                w.vendor.assign ((const char*) b + k, e - k);
                break;
            }
            k = e;
        }
    }

    // XML preset blob (Waves / Waveshell ...)
    const std::string body ((const char*) b, n);
    size_t x0 = body.find ("<PresetChunkXMLTree");
    size_t x1 = std::string::npos;
    if (x0 != std::string::npos)
    {
        x1 = body.find ("</PresetChunkXMLTree>", x0);
        if (x1 != std::string::npos) x1 += std::strlen ("</PresetChunkXMLTree>");
    }
    else
    {
        x0 = body.find ("<Preset");
        if (x0 != std::string::npos)
        {
            x1 = body.find ("</Preset>", x0);
            if (x1 != std::string::npos) x1 += std::strlen ("</Preset>");
        }
    }
    if (x0 != std::string::npos && x1 != std::string::npos && x1 > x0 && x1 <= n)
    {
        w.xmlPreset.assign (body, x0, x1 - x0);
        // preset name comes from the Name="..." attribute of the <Preset> tag
        size_t presetAt = body.find ("<Preset\t", x0);
        const size_t presetSp = body.find ("<Preset ", x0);
        if (presetAt == std::string::npos || (presetSp != std::string::npos && presetSp < presetAt)) presetAt = presetSp;
        if (presetAt != std::string::npos && presetAt < x1)
        {
            const size_t tagEnd = body.find ('>', presetAt);
            const size_t nameAt = body.find ("Name=\"", presetAt);
            if (nameAt != std::string::npos && (tagEnd == std::string::npos || nameAt < tagEnd))
            {
                const size_t vs = nameAt + 6;
                const size_t ve = body.find ('"', vs);
                if (ve != std::string::npos && ve <= x1) w.presetName = body.substr (vs, ve - vs);
            }
        }
    }

    // Raw plugin chunk: everything after the vendor string, trailing NULs trimmed.
    if (pathEnd != 0 && w.vendor.size() > 0)
    {
        size_t c0 = pathEnd + w.vendor.size();
        // skip the remaining bytes of the vendor record header (id + NUL pad)
        while (c0 < n && c0 < pathEnd + w.vendor.size() + 8 && b[c0] == 0) ++c0;
        if (c0 < n)
        {
            size_t c1 = n;
            while (c1 > c0 && b[c1 - 1] == 0) --c1;
            if (c1 > c0) w.chunk.assign (b + c0, b + c1);
        }
    }

    w.valid = ! w.pluginName.empty();
    return w;
}

// ---------------------------------------------------------------------------
// event stream parsing
// ---------------------------------------------------------------------------
void parseEventStream (const uint8_t* d, size_t n, PresetFile& f)
{
    size_t i = 0;
    int32_t cur = -1; // index of the current slot
    std::string pendingChain; // 0xCB seen before any 0xC9

    while (i < n)
    {
        const uint8_t id = d[i++];
        uint64_t len64 = 0;
        if (id < 64) len64 = 1;
        else if (id < 128) len64 = 2;
        else if (id < 192) len64 = 4;
        else if (! readVarint (d, n, i, len64))
        {
            if (f.error.empty()) f.error = "truncated event length";
            break;
        }
        if (len64 > (uint64_t) (n - i))
        {
            if (f.error.empty()) f.error = "truncated event payload";
            break;
        }
        const uint8_t* p = d + i;
        const size_t l = (size_t) len64;
        i += l;

        switch (id)
        {
            case 0xC7:
                f.flVersion = decodeFstString (p, l);
                break;

            case 0xC9:
            {
                PluginSlot s;
                s.pluginName = decodeFstString (p, l);
                f.slots.push_back (std::move (s));
                cur = (int32_t) f.slots.size() - 1;
                break;
            }

            case 0xCB:
            {
                const std::string val = decodeFstString (p, l);
                if (cur >= 0) f.slots[(size_t) cur].presetName = val;
                else if (pendingChain.empty()) pendingChain = val;
                break;
            }

            case 0xCC:
                f.chainName = decodeFstString (p, l);
                break;

            case 0xD4:
            {
                if (cur < 0) break;
                PluginSlot& s = f.slots[(size_t) cur];
                s.paramsOld.clear();
                for (size_t k = 0; k + 4 <= l; k += 4) s.paramsOld.push_back (rdI32 (p + k));
                if (! s.paramsOld.empty()) s.order = s.paramsOld[0];
                break;
            }

            case 0xD5:
            {
                if (cur < 0) break;
                PluginSlot& s = f.slots[(size_t) cur];
                s.paramsNew.assign (p, p + l);
                if (s.pluginName.find ("Wrapper") != std::string::npos)
                    s.wrapped = scanWrapper (s.paramsNew);
                break;
            }

            default:
                break; // 0x9B, 0x80, 0x62, 0x1C, 0x25, 0x9F, 0xE1, ... ignored
        }
    }

    if (f.chainName.empty() && ! pendingChain.empty()) f.chainName = pendingChain;
    // FL stores the 0xCC chain name once, before the first slot; repeat it on
    // the first slot (slot 0) the way the header documents it.
    if (! f.slots.empty() && ! f.chainName.empty()) f.slots[0].mixPresetName = f.chainName;
}

void parseImpl (const uint8_t* data, size_t size, PresetFile& f)
{
    bool sawDt = false;
    size_t i = 0;
    while (i + 8 <= size)
    {
        const uint8_t* tag = data + i;
        const uint32_t len = rdU32 (data + i + 4);
        i += 8;
        if (len > size - i)
        {
            if (std::memcmp (tag, "FLdt", 4) == 0)
            {
                parseEventStream (data + i, size - i, f);
                sawDt = true;
                f.error = "truncated FLdt chunk";
            }
            else if (f.error.empty())
            {
                f.error = "truncated chunk";
            }
            break;
        }
        if (std::memcmp (tag, "FLdt", 4) == 0)
        {
            parseEventStream (data + i, len, f);
            sawDt = true;
        }
        i += len;
    }
    if (! sawDt && f.error.empty()) f.error = "no FLdt chunk";
    f.valid = sawDt && f.error.empty();
}

// ---------------------------------------------------------------------------
// knob scaling helpers for the plugin decoders
// ---------------------------------------------------------------------------
// FL stores effect knob values either as 0..65535 fixed point (older / generic
// VST path) or as 0..1000 thousandths (the native FL plugins in every file we
// have).  Every value in the 13 real files is <= 1000, so pick the scale from
// the magnitude: values within 0..1000 are treated as thousandths, larger ones
// as 16-bit.  Dividing the observed 0..1000 values by 65535 would report every
// knob as about 1%, which does not match the files.
inline double knobFull (int32_t maxAbs) { return maxAbs <= 1000 ? 1000.0 : 65535.0; }

int32_t maxAbsOf (const int32_t* v, size_t n)
{
    int64_t m = 0;
    for (size_t i = 0; i < n; ++i)
    {
        int64_t a = v[i] < 0 ? - (int64_t) v[i] : (int64_t) v[i];
        if (a > m) m = a;
    }
    return (int32_t) (m > 0x7fffffff ? 0x7fffffff : m);
}

bool readInts (const std::vector<uint8_t>& d, std::vector<int32_t>& out)
{
    if (d.size() < 4) return false;
    const size_t n = d.size() / 4;
    out.resize (n);
    for (size_t i = 0; i < n; ++i) out[i] = rdI32 (d.data() + i * 4);
    return true;
}

// case insensitive substring search over an already lower-cased haystack
bool has (const std::string& lower, const char* needle)
{
    return lower.find (needle) != std::string::npos;
}

std::string lowerCopy (const std::string& s)
{
    std::string o = s;
    for (char& c : o)
        if (c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');
    return o;
}

// Classifies a wrapped plugin (used by describe(), keeps the public classify()
// signature unchanged).
EffectKind classifyWrapped (const WrappedPlugin& w)
{
    std::string s = lowerCopy (w.pluginName + " " + w.vendor + " " + w.presetName + " " + w.xmlPreset.substr (0, 512));
    if (has (s, "auto-tune") || has (s, "autotune") || has (s, "antares")) return EffectKind::Autotune;
    if (has (s, "waves") || has (s, "waveshell") || has (s, "cla-") || has (s, "c1gate")) return EffectKind::Wrapper;
    if (has (s, "reverb") || has (s, "chamber")) return EffectKind::Reverb;
    if (has (s, "delay")) return EffectKind::Delay;
    if (has (s, "compress")) return EffectKind::Compressor;
    if (has (s, "equalizer") || has (s, "eq")) return EffectKind::Eq;
    return EffectKind::Wrapper;
}
} // namespace

// ---------------------------------------------------------------------------
// parse / load / describe / serialise / save
// ---------------------------------------------------------------------------
PresetFile parse (const uint8_t* data, size_t size)
{
    PresetFile f;
    try
    {
        if (data == nullptr || size < 8)
        {
            f.error = "input too small";
            return f;
        }
        parseImpl (data, size, f);
    }
    catch (...)
    {
        f.valid = false;
        if (f.error.empty()) f.error = "exception while parsing";
    }
    return f;
}

PresetFile loadFile (const std::string& path)
{
    PresetFile f;
    try
    {
        std::ifstream in (path, std::ios::binary);
        if (! in)
        {
            f.error = "cannot open file: " + path;
            return f;
        }
        std::vector<uint8_t> buf ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
        if (buf.empty())
        {
            f.error = "empty file: " + path;
            return f;
        }
        return parse (buf.data(), buf.size());
    }
    catch (...)
    {
        f.valid = false;
        if (f.error.empty()) f.error = "exception while reading " + path;
        return f;
    }
}

std::string PresetFile::describe() const
{
    try
    {
        std::ostringstream os;
        os << "fst preset: valid=" << (valid ? "yes" : "no")
           << " chain=\"" << (chainName.empty() ? std::string ("<none>") : chainName) << "\""
           << " flVersion=" << (flVersion.empty() ? std::string ("<unknown>") : flVersion)
           << " slots=" << slots.size() << "\n";
        if (! error.empty()) os << "  error: " << error << "\n";

        for (size_t i = 0; i < slots.size(); ++i)
        {
            const PluginSlot& s = slots[i];
            os << "  [" << i << "] order=" << s.order
               << " plugin=\"" << s.pluginName << "\""
               << " preset=\"" << s.presetName << "\""
               << " kind=" << effectKindName (classify (s.pluginName))
               << " paramsOld=" << s.paramsOld.size()
               << " paramsNew=" << s.paramsNew.size();
            if (s.paramsOld.size() > 1) os << " (slotIndex=" << s.paramsOld[1] << ")";
            os << "\n";
            if (! s.mixPresetName.empty()) os << "      chainName=\"" << s.mixPresetName << "\"\n";
            if (s.wrapped.valid)
            {
                os << "      wrapped: plugin=\"" << s.wrapped.pluginName << "\""
                   << " vendor=\"" << s.wrapped.vendor << "\""
                   << " preset=\"" << s.wrapped.presetName << "\""
                   << " chunkName=\"" << s.wrapped.chunkName << "\""
                   << " chunkBytes=" << s.wrapped.chunk.size()
                   << " xmlBytes=" << s.wrapped.xmlPreset.size()
                   << " wrappedKind=" << effectKindName (classifyWrapped (s.wrapped)) << "\n";
                if (! s.wrapped.originalPath.empty())
                    os << "      wrappedPath=\"" << s.wrapped.originalPath << "\"\n";
            }
        }
        return os.str();
    }
    catch (...)
    {
        return "<describe() failed>\n";
    }
}

std::vector<uint8_t> serialise (const PresetFile& file)
{
    try
    {
        std::vector<uint8_t> dt;
        {
            static const char ver[] = "20.1.1.795";
            putEvent (dt, 0xC7, (const uint8_t*) ver, sizeof (ver)); // includes the NUL
        }
        if (! file.chainName.empty())
        {
            const std::vector<uint8_t> n = utf8ToUtf16le (file.chainName, true);
            putEvent (dt, 0xCC, n.data(), n.size());
        }
        for (size_t i = 0; i < file.slots.size(); ++i)
        {
            const PluginSlot& s = file.slots[i];
            {
                const std::vector<uint8_t> n = utf8ToUtf16le (s.pluginName, true);
                putEvent (dt, 0xC9, n.data(), n.size());
            }
            if (! s.presetName.empty())
            {
                const std::vector<uint8_t> n = utf8ToUtf16le (s.presetName, true);
                putEvent (dt, 0xCB, n.data(), n.size());
            }
            int32_t blk[13] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
            if (s.paramsOld.size() >= 13)
            {
                for (size_t k = 0; k < 13; ++k) blk[k] = s.paramsOld[k];
                blk[0] = s.order;
            }
            else
            {
                blk[0] = s.order;
                blk[1] = (int32_t) i;
            }
            std::vector<uint8_t> raw;
            raw.reserve (52);
            for (size_t k = 0; k < 13; ++k) putI32 (raw, blk[k]);
            putEvent (dt, 0xD4, raw.data(), raw.size());
            if (! s.paramsNew.empty())
                putEvent (dt, 0xD5, s.paramsNew.data(), s.paramsNew.size());
        }

        std::vector<uint8_t> out;
        out.reserve (dt.size() + 24);
        out.insert (out.end(), { 'F', 'L', 'h', 'd' });
        putU32 (out, 6);
        // header body observed in "20.1.x" files: 30 00 6c 00 60 00
        out.insert (out.end(), { 0x30, 0x00, 0x6c, 0x00, 0x60, 0x00 });
        out.insert (out.end(), { 'F', 'L', 'd', 't' });
        putU32 (out, (uint32_t) dt.size());
        out.insert (out.end(), dt.begin(), dt.end());
        return out;
    }
    catch (...)
    {
        return {};
    }
}

bool saveFile (const PresetFile& file, const std::string& path)
{
    try
    {
        const std::vector<uint8_t> bytes = serialise (file);
        if (bytes.empty()) return false;
        std::ofstream out (path, std::ios::binary | std::ios::trunc);
        if (! out) return false;
        out.write ((const char*) bytes.data(), (std::streamsize) bytes.size());
        return (bool) out;
    }
    catch (...)
    {
        return false;
    }
}

// ---------------------------------------------------------------------------
// plugin decoders — everything here is best effort / approximate, documented
// per function, and never throws.
// ---------------------------------------------------------------------------

// Fruity Parametric EQ 2 (309 bytes, all real files identical layout):
//   word[0]      = 3           (band count / version marker)
//   word[1..7]   = band gains in 1/100 dB  (observed -1800..+940 -> -18..+9.4 dB)
//   word[8..14]  = band frequencies, 0..65535 -> 20 * 1000^(v/65535) Hz
//                  (observed 4523 -> 64 Hz, 25486 -> 290 Hz, 40050 -> 1.34 kHz,
//                   54613 -> 5.7 kHz, i.e. exactly the FL band positions)
//   word[15..21] = band widths, 0..65535; default band value is 25412
//   word[22..28] = filter type per band: 0 = band bypassed, 1 = flat,
//                  3 = low pass/shelf, 5 = notch, 6 = peaking, 7 = high pass
//   word[29..]   = a second, preset-template area (freqs 10923..54613, types
//                  5,6,6,6,6,6,7 with gains 0) that is byte identical in every
//                  file -> ignored.
// The bandwidth mapping (0.05..10 octaves, logarithmic) is a guess: the raw
// word is only a normalised 0..65535 knob value.
Eq2State decodeEq2 (const std::vector<uint8_t>& paramsNew)
{
    Eq2State st;
    try
    {
        std::vector<int32_t> w;
        if (! readInts (paramsNew, w)) return st;
        if (w.size() < 29) return st;
        if (w[0] <= 0 || w[0] > 16) return st; // not the layout we know

        for (int b = 0; b < 7; ++b)
        {
            const double fv = clampD ((double) w[8 + b], 0.0, 65535.0) / 65535.0;
            st.freq[b] = (float) (20.0 * std::pow (1000.0, fv)); // 20 Hz .. 20 kHz
            st.gainDb[b] = (float) clampD ((double) w[1 + b] / 100.0, -36.0, 36.0);
            const double bw = clampD ((double) w[15 + b], 0.0, 65535.0) / 65535.0;
            st.bandwidth[b] = (float) (0.05 * std::pow (200.0, bw)); // 0.05 .. 10 oct
            st.enabled[b] = (w[22 + b] != 0);
        }
        st.valid = true;
    }
    catch (...) {}
    return st;
}

// Fruity Compressor (32 bytes = 8 int32), e.g. 'ANGELUS SNOWBALL PRESET.fst':
//   02 00 00 00 | 99 ff ff ff | 49 00 00 00 | 52 00 00 00 | 8c 00 00 00 |
//   c6 02 00 00 | 03 00 00 00 | 01 00 00 00
//   = { 2, -103, 73, 82, 140, 710, 3, 1 }
// word[0] is a type/param-count word (always 2 in the files, == 1 elsewhere),
// words[1..6] are the knobs (word[1] is negative in all files -> a signed
// threshold offset), word[7] is a mode word (1).
// Mapping (approximate — FL's exact curve is unknown):
//   thresholdDb = -36 + v0 * 48   (v0 = -103 -> about -41 dB, plausible)
//   ratio       = 1 + v1 * 19
//   attackMs    = 0.1 + v2 * 200
//   releaseMs   = 5 + v3 * 2000
//   gainDb      = v4 * 24
//   kneeDb      = v5 * 12
// where v = word/1000 (or /65535 when the file uses the 16-bit scale, see
// knobFull()).  valid is true whenever the size is exactly 32.
CompState decodeFruityCompressor (const std::vector<uint8_t>& paramsNew)
{
    CompState st;
    try
    {
        if (paramsNew.size() != 32) return st;
        std::vector<int32_t> w;
        if (! readInts (paramsNew, w)) return st;

        size_t base = (w[0] >= 0 && w[0] <= 4) ? 1 : 0; // skip flags/count word
        if (w.size() < base + 6) return st;
        const int32_t* v = w.data() + base;
        const double full = knobFull (maxAbsOf (v, 6));
        auto f = [&] (int k) { return (double) v[k] / full; };

        st.thresholdDb = (float) clampD (-36.0 + f (0) * 48.0, -60.0, 0.0);
        st.ratio = (float) clampD (1.0 + f (1) * 19.0, 1.0, 20.0);
        st.attackMs = (float) clampD (0.1 + f (2) * 200.0, 0.1, 200.0);
        st.releaseMs = (float) clampD (5.0 + f (3) * 2000.0, 5.0, 2000.0);
        st.gainDb = (float) clampD (f (4) * 24.0, -24.0, 24.0);
        st.kneeDb = (float) clampD (f (5) * 12.0, 0.0, 12.0);
        st.valid = true;
    }
    catch (...) {}
    return st;
}

// Fruity Reeverb 2, 66 bytes (16 int32 + 2 trailing bytes) or 58 bytes (14
// int32 + 2), e.g. 66 byte block from 'Gamo - Main Vocals.fst':
//   { 10001, 75, 40, 0, 50, 100, 15, 40, 100, 500, 0, 128, 64, 49, 700, 0 }
// and 58 byte block from 'Lil Tracy Vocal Effects.fst':
//   {  9999, 75, 40, 0, 50, 100, 12, 40, 100, 500, 0, 141, 64, 38 }
// word[0] is a magic/type word (0x2711 / 0x270f ~ 10000), not the room size.
// Approximate mapping of the knob words that follow it:
//   size (room)  = w[1] / 100      (0.75..1.00 in the files)
//   damp         = w[2] / 100      (0.12..0.60)
//   predelayMs   = w[9]            (330..500 ms)
//   wet          = w[6] / 100      (0.12..0.38)
//   dry          = w[7] / 100      (0.30..1.00)
//   width        = w[12] / 100     (0.64 / 1.28 -> clamped to 0..2)
//   lowCutHz     = 20 + w[4] * 4   (w[4] = 17..68 -> 88..292 Hz)
//   highCutHz    = 20000 - w[13] * 100  (w[13] = 38..67 -> 13.3..16.2 kHz)
// valid requires >= 32 bytes and at least 10 words.
ReverbState decodeReeverb2 (const std::vector<uint8_t>& paramsNew)
{
    ReverbState st;
    try
    {
        if (paramsNew.size() < 32) return st;
        std::vector<int32_t> w;
        if (! readInts (paramsNew, w)) return st;
        if (w.size() < 10) return st;
        auto at = [&w] (size_t i) -> int32_t { return i < w.size() ? w[i] : 0; };

        st.size = (float) clamp01 ((double) at (1) / 100.0);
        st.damp = (float) clamp01 ((double) at (2) / 100.0);
        st.wet = (float) clamp01 ((double) at (6) / 100.0);
        st.dry = (float) clamp01 ((double) at (7) / 100.0);
        st.predelayMs = (float) clampD ((double) at (9), 0.0, 2000.0);
        st.width = (float) clampD ((double) at (12) / 100.0, 0.0, 2.0);
        st.lowCutHz = (float) clampD (20.0 + (double) at (4) * 4.0, 20.0, 2000.0);
        st.highCutHz = (float) clampD (20000.0 - (double) at (13) * 100.0, 1000.0, 20000.0);
        st.valid = true;
    }
    catch (...) {}
    return st;
}

// Fruity Delay 2 (32 bytes) and Fruity Delay 3 (108 bytes).
//   32 bytes: { 0, 58, 128, 64, 380, 0, 0, 128 }  ('Gamo - Adlibs.fst')
//             { 0, 49, 128, 64, 380, 0, 0, 128 }  ('Gamo - Main Vocals.fst')
//   108 bytes: { 1, 6000, 2, 0, 0, 400, 3000, 500, 6000, 3000, 1275, 0, 0, 0,
//                1, 5260, 2, 3818, 2142, 2485, 0, 0, 60000, 6000, 6000, 0, 6000 }
//               ('DELAY AYY.fst' / 'CRAZY ASS EQ.fst', 400 vs 96 for v[5])
// Word 0 is a count/flags word.  Mapping (approximate, FL's real curve is not
// known):
//   Delay 2: feedback = w[1]/1000, mix = w[2]/255 (128 -> 0.50),
//            timeMs = w[3] * 5 (64 -> 320 ms)
//   Delay 3: mix = w[5]/1000, feedback = w[7]/1000 (0.50),
//            timeMs = w[6]/10 (3000 -> 300 ms)
// valid only for the two known sizes.
DelayState decodeFruityDelay (const std::vector<uint8_t>& paramsNew)
{
    DelayState st;
    try
    {
        const size_t sz = paramsNew.size();
        if (sz != 32 && sz != 108) return st;
        std::vector<int32_t> w;
        if (! readInts (paramsNew, w)) return st;

        if (sz == 32)
        {
            if (w.size() < 5) return st;
            st.feedback = (float) clamp01 ((double) w[1] / 1000.0);
            st.mix = (float) clamp01 ((double) w[2] / 255.0);
            st.timeMs = (float) clampD ((double) w[3] * 5.0, 1.0, 4000.0);
        }
        else
        {
            if (w.size() < 27) return st;
            st.mix = (float) clamp01 ((double) w[5] / 1000.0);
            st.feedback = (float) clamp01 ((double) w[7] / 1000.0);
            st.timeMs = (float) clampD ((double) w[6] / 10.0, 1.0, 4000.0);
        }
        st.valid = true;
    }
    catch (...) {}
    return st;
}

// Fruity Limiter (168 bytes = 42 int32), e.g. 'ANGELUS SNOWBALL PRESET.fst':
//   { 6, 1061, 1000, 581, 1115, 3, 5000, 3, 2882, 1000, 0, 0, 0, 6666, 1, 650,
//     0, 0, 4187, 1000, 1000, 1000, 1115, 3, 5000, 3, 2882, 1000, 0, 0, 0,
//     6666, 1, 650, 1000, 0, 4187, 50, 0, 16843009, 0, 0 }
// The block from word[19] on is byte identical in all files (default template).
// word[0] = 6, the rest are 0..1000 knob values.  Approximate mapping:
//   ceilingDb   = -w[3]/1000        (581..1000 -> -1.0 .. -0.58 dB)
//   gainDb      = (w[1]-1000)/1000*12  (-?..+3.3 dB)
//   thresholdDb = -(w[1]/1000)*6    (-6 .. -7.7 dB)
//   attackMs    = w[4]/1000*5       (1115 -> 5.6 ms)
//   releaseMs   = w[6]/1000*20      (5000 -> 100 ms)
// valid only when the size is exactly 168.
LimiterState decodeFruityLimiter (const std::vector<uint8_t>& paramsNew)
{
    LimiterState st;
    try
    {
        if (paramsNew.size() != 168) return st;
        std::vector<int32_t> w;
        if (! readInts (paramsNew, w)) return st;
        if (w.size() < 19) return st;

        st.ceilingDb = (float) clampD (-(double) w[3] / 1000.0, -24.0, 0.0);
        st.gainDb = (float) clampD (((double) w[1] - 1000.0) / 1000.0 * 12.0, -24.0, 24.0);
        st.thresholdDb = (float) clampD (-(double) w[1] / 1000.0 * 6.0, -60.0, 0.0);
        st.attackMs = (float) clampD ((double) w[4] / 1000.0 * 5.0, 0.01, 200.0);
        st.releaseMs = (float) clampD ((double) w[6] / 1000.0 * 20.0, 1.0, 3000.0);
        st.valid = true;
    }
    catch (...) {}
    return st;
}

// Soundgoodizer (12 bytes = 3 int32):
//   { 3, 2, 384 }  ('ANGELUS SNOWBALL PRESET ADLIBS...'), { 3, 3, 679 }
//   ('Gamo - Main Vocals.fst'), { 3, 0, 351 }
// word[0] = 3 (word count), word[1] = mode (0..3), word[2] = amount.  The
// amount word is 0..1000 (384 -> 38%, 679 -> 68%), NOT 0..65535 — dividing by
// 65535 would give 0.6%.  knobFull() keeps the 16-bit path open for other files.
SoundgoodizerState decodeSoundgoodizer (const std::vector<uint8_t>& paramsNew)
{
    SoundgoodizerState st;
    try
    {
        if (paramsNew.size() < 12) return st;
        std::vector<int32_t> w;
        if (! readInts (paramsNew, w)) return st;
        if (w.size() < 3) return st;

        st.mode = (int) clampD ((double) w[1], 0.0, 3.0);
        const double full = knobFull (w[2] < 0 ? -w[2] : w[2]);
        st.amount = (float) clamp01 ((double) w[2] / full);
        st.valid = true;
    }
    catch (...) {}
    return st;
}

// Pitcher / NewTone state (160 bytes).  Header: LE uint32 'FLSS', uint32
// payload size (0x98 = 152), LE uint32 'PTR1' ("31 52 54 50" in file order),
// then floats:
//   offset 12  = 1.0   -> mix
//   offset 16  = 1.0   -> correction amount
//   offset 20  = 0.0
//   offset 24  = 0.5   -> speed (all 4 Pitcher slots in the files are the
//                          default preset: 1.0 / 1.0 / 0.0 / 0.5, plus 0.5 at
//                          offsets 80..92 and 104, 2.0 at 124 and 140)
//   offset 144..155 = 12 small bytes (01 00 01 00 01 01 00 01 00 01 01 00)
//                     which look like key/scale/channel enums -> key = byte
//                     144, scale = byte 146 (both 1 in the default preset).
// valid requires >= 64 bytes and the 'FLSS' magic (either byte order).
PitcherState decodePitcher (const std::vector<uint8_t>& paramsNew)
{
    PitcherState st;
    try
    {
        if (paramsNew.size() < 64) return st;
        const uint8_t* p = paramsNew.data();
        const uint32_t magic = rdU32 (p);
        if (magic != 0x464C5353u && magic != 0x53534C46u) return st; // 'FLSS'

        const float mix = rdF32 (p + 12);
        const float corr = rdF32 (p + 16);
        const float speed = rdF32 (p + 24);
        if (std::isfinite (mix)) st.mix = (float) clampD ((double) mix, 0.0, 1.0);
        if (std::isfinite (corr)) st.correction = (float) clampD ((double) corr, 0.0, 1.0);
        if (std::isfinite (speed)) st.speed = (float) clampD ((double) speed, 0.0, 1.0);

        if (paramsNew.size() >= 148)
        {
            const uint8_t k = p[144], sc = p[146];
            st.key = k <= 11 ? (int) k : 0;      // 0 = C .. 11 = B
            st.scale = sc <= 31 ? (int) sc : 0;  // scale / mode enum
        }
        st.valid = true;
    }
    catch (...) {}
    return st;
}

// ---------------------------------------------------------------------------
// classify
// ---------------------------------------------------------------------------
EffectKind classify (const std::string& flPluginName)
{
    try
    {
        const std::string s = lowerCopy (flPluginName);
        if (has (s, "wrapper")) return EffectKind::Wrapper;
        if (has (s, "parametric eq") || has (s, "equalizer") || has (s, "equo")) return EffectKind::Eq;
        if (has (s, "compressor")) return EffectKind::Compressor;
        if (has (s, "limiter") || has (s, "maximus") || has (s, "soundgoodizer")) return EffectKind::Limiter;
        if (has (s, "reeverb") || has (s, "reverb") || has (s, "reverb2")) return EffectKind::Reverb;
        if (has (s, "delay") || has (s, "echo")) return EffectKind::Delay;
        if (has (s, "phaser")) return EffectKind::Phaser;
        if (has (s, "flangus") || has (s, "flanger")) return EffectKind::Flanger;
        if (has (s, "chorus")) return EffectKind::Chorus;
        if (has (s, "blood overdrive") || has (s, "fast dist") || has (s, "soft clipper") || has (s, "distructor") || has (s, "saturation"))
            return EffectKind::Saturation;
        if (has (s, "pitcher") || has (s, "newtone") || has (s, "autotune") || has (s, "auto-tune")) return EffectKind::Autotune;
    }
    catch (...) {}
    return EffectKind::Unknown;
}

const char* effectKindName (EffectKind k)
{
    switch (k)
    {
        case EffectKind::Eq: return "Eq";
        case EffectKind::Compressor: return "Compressor";
        case EffectKind::Limiter: return "Limiter";
        case EffectKind::Reverb: return "Reverb";
        case EffectKind::Delay: return "Delay";
        case EffectKind::Phaser: return "Phaser";
        case EffectKind::Flanger: return "Flanger";
        case EffectKind::Chorus: return "Chorus";
        case EffectKind::Saturation: return "Saturation";
        case EffectKind::Autotune: return "Autotune";
        case EffectKind::Wrapper: return "Wrapper";
        default: return "Unknown";
    }
}
} // namespace vv::fst
