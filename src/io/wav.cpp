#include "io/wav.h"
#include "dsp/util.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <filesystem>
#include <cerrno>

namespace ms::io {
namespace {
void put_u32(std::FILE* f, uint32_t v) { std::fwrite(&v, 4, 1, f); }
void put_u16(std::FILE* f, uint16_t v) { std::fwrite(&v, 2, 1, f); }

uint32_t rd_u32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint16_t rd_u16(const uint8_t* p) {
  return static_cast<uint16_t>(static_cast<uint32_t>(p[0]) |
                               (static_cast<uint32_t>(p[1]) << 8));
}
bool tag_eq(const uint8_t* p, const char* t) {
  return p[0] == static_cast<uint8_t>(t[0]) && p[1] == static_cast<uint8_t>(t[1]) &&
         p[2] == static_cast<uint8_t>(t[2]) && p[3] == static_cast<uint8_t>(t[3]);
}
// Everything before the samples, for `format` (1 = PCM, 3 = float): canonical
// 44 bytes, or 68 with WAVE_FORMAT_EXTENSIBLE past two channels.
constexpr uint32_t kPlain = 16, kExtensible = 40;
uint32_t fmt_bytes(int channels) { return channels > 2 ? kExtensible : kPlain; }
void put_header(std::FILE* f, uint16_t format, uint16_t ch, int rate, uint16_t bits,
                uint32_t data_bytes) {
  const uint16_t block = static_cast<uint16_t>(ch * (bits / 8));
  std::fwrite("RIFF", 1, 4, f);
  put_u32(f, 20 + fmt_bytes(ch) + data_bytes);
  std::fwrite("WAVE", 1, 4, f);
  std::fwrite("fmt ", 1, 4, f);
  put_u32(f, fmt_bytes(ch));
  put_u16(f, ch > 2 ? 0xFFFE : format);
  put_u16(f, ch);
  put_u32(f, static_cast<uint32_t>(rate));
  put_u32(f, static_cast<uint32_t>(rate) * block);
  put_u16(f, block);
  put_u16(f, bits);
  if (ch > 2) {
    put_u16(f, 22);
    put_u16(f, bits);
    put_u32(f, wave_channel_mask(ch));
    put_u16(f, format);  // the SubFormat GUID starts with the format code
    std::fwrite("\x00\x00\x00\x00\x10\x00\x80\x00\x00\xAA\x00\x38\x9B\x71", 1, 14, f);
  }
  std::fwrite("data", 1, 4, f);
  put_u32(f, data_bytes);
}

}  // namespace

uint32_t wave_channel_mask(size_t channels) {
  switch (channels) {
    case 2: return 0x3;
    case 4: return 0x33;
    case 6: return 0x3F;
    case 8: return 0x63F;
    default: return 0;
  }
}

bool write_wav_header(std::FILE* f, size_t frames, int channels, int rate, int bits) {
  if (bits != 16 && bits != 24 && bits != 32) return false;
  if (channels < 1 || channels > UINT16_MAX / 4 || rate < 1) return false;
  const auto block = static_cast<unsigned>(channels * (bits / 8));
  if (static_cast<unsigned>(rate) > UINT32_MAX / block || frames > (UINT32_MAX - 20u - fmt_bytes(channels)) / block)
    return false;
  put_header(f, bits == 32 ? 3 : 1, static_cast<uint16_t>(channels), rate,
             static_cast<uint16_t>(bits), static_cast<uint32_t>(frames * block));
  return !std::ferror(f);
}

// Preserve the dither sequence across block boundaries.
bool write_samples(std::FILE* f, const float* interleaved, size_t n, int bits, uint32_t& seed) {
  if (bits == 32) return std::fwrite(interleaved, sizeof(float), n, f) == n;
  if (bits != 16 && bits != 24) return false;
  const size_t bytes = static_cast<size_t>(bits / 8);
  const double full = bits == 16 ? 32768.0 : 8388608.0;
  auto uniform = [&seed] { return static_cast<double>(ms::dsp::xorshift32(seed)) / 4294967296.0; };
  std::vector<uint8_t> out(n * bytes);
  for (size_t i = 0; i < n; ++i) {
    // Triangular PDF: the sum of two uniforms spans +-1 LSB.
    const double x = static_cast<double>(interleaved[i]) * full + uniform() - uniform();
    const double q = std::clamp(std::round(std::isfinite(x) ? x : 0.0), -full, full - 1.0);
    const auto v = static_cast<uint32_t>(static_cast<int32_t>(q));
    for (size_t b = 0; b < bytes; ++b) out[i * bytes + b] = static_cast<uint8_t>(v >> (8 * b));
  }
  const size_t written = std::fwrite(out.data(), 1, out.size(), f);
  return written == out.size();
}

bool write_wav_pcm(const std::string& path, const float* interleaved,
                   size_t frames, int channels, int sample_rate, int bits) {
  if (bits != 16 && bits != 24) return false;
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  uint32_t seed = 0x9E3779B9u;
  const bool ok = write_wav_header(f, frames, channels, sample_rate, bits) &&
      write_samples(f, interleaved, frames * static_cast<size_t>(channels), bits, seed);
  return std::fclose(f) == 0 && ok;
}

namespace {
bool write_all(std::FILE* f, const float* samples, size_t frames, int channels, int rate) {
  const auto count = frames * static_cast<size_t>(channels);
  const bool ok = write_wav_header(f, frames, channels, rate) &&
                  std::fwrite(samples, sizeof(float), count, f) == count;
  return std::fclose(f) == 0 && ok;
}
}  // namespace

bool write_wav_f32(const std::string& path, const float* samples, size_t frames, int channels, int rate) {
  auto* file = std::fopen(path.c_str(), "wb");
  return file && write_all(file, samples, frames, channels, rate);
}

bool write_wav_take(std::string& path, const float* samples, size_t frames, int rate) {
  const std::filesystem::path base(path);
  for (size_t take = 1; ; ++take) {
    if (take > 1)
      path = (base.parent_path() / (base.stem().string() + "." + std::to_string(take) + base.extension().string())).string();
    if (auto* f = std::fopen(path.c_str(), "wbx")) {
      if (write_all(f, samples, frames, 2, rate)) return true;
      std::remove(path.c_str());  // exclusively created by this call
      return false;
    }
    if (errno != EEXIST) return false;
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) return false;
  }
}

namespace {
// What the chunk walk found: the fmt fields and the data chunk's bytes.
struct Layout {
  uint16_t fmt = 0, channels = 0, bits = 0;
  uint32_t rate = 0;
  const uint8_t* data = nullptr;
  size_t data_len = 0;
  bool have_fmt = false;
};

// Walk chunks from offset 12, honoring each chunk's declared size and the
// RIFF word-alignment pad after odd-sized chunk bodies.
Layout walk_chunks(const std::vector<uint8_t>& buf) {
  Layout w;
  size_t pos = 12;
  while (pos + 8 <= buf.size()) {
    const uint8_t* chunk = &buf[pos];
    uint32_t csize = rd_u32(chunk + 4);
    const size_t body = pos + 8;
    if (body + csize > buf.size()) csize = static_cast<uint32_t>(buf.size() - body);

    if (tag_eq(chunk, "fmt ") && csize >= 16) {
      w.fmt = rd_u16(&buf[body]);
      w.channels = rd_u16(&buf[body + 2]);
      w.rate = rd_u32(&buf[body + 4]);
      w.bits = rd_u16(&buf[body + 14]);
      // WAVE_FORMAT_EXTENSIBLE: the real format code is the first two bytes of
      // the SubFormat GUID at offset 24 within the fmt chunk.
      if (w.fmt == 0xFFFE && csize >= 40) w.fmt = rd_u16(&buf[body + 24]);
      w.have_fmt = true;
    } else if (tag_eq(chunk, "data")) {
      w.data = &buf[body];
      w.data_len = csize;
    }
    pos = body + csize + (csize & 1u);
  }
  return w;
}

float f32_sample(const uint8_t* q) {
  float v;
  std::memcpy(&v, q, 4);
  return v;
}
float s16_sample(const uint8_t* q) {
  int16_t v;
  std::memcpy(&v, q, 2);
  return static_cast<float>(v) / 32768.0f;
}
float s24_sample(const uint8_t* q) {
  uint32_t u = static_cast<uint32_t>(q[0]) | (static_cast<uint32_t>(q[1]) << 8) |
               (static_cast<uint32_t>(q[2]) << 16);
  if (u & 0x800000u) u |= 0xFF000000u;  // sign-extend 24 -> 32
  return static_cast<float>(static_cast<int32_t>(u)) / 8388608.0f;
}
float s32_sample(const uint8_t* q) {
  int32_t v;
  std::memcpy(&v, q, 4);
  return static_cast<float>(v) / 2147483648.0f;
}

// Sample decoder for a (format code, bit depth) pair; nullptr if unsupported.
using Decoder = float (*)(const uint8_t*);
Decoder decoder_for(uint16_t fmt, uint16_t bits) {
  if (fmt == 3) return bits == 32 ? &f32_sample : nullptr;  // IEEE float
  if (fmt != 1) return nullptr;                             // PCM integer
  switch (bits) {
    case 16: return &s16_sample;
    case 24: return &s24_sample;
    case 32: return &s32_sample;
    default: return nullptr;
  }
}

bool read_all(const std::string& path, std::vector<uint8_t>& buf) {
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return false;
  std::fseek(f, 0, SEEK_END);
  const long sz = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  if (sz < 44) { std::fclose(f); return false; }
  buf.resize(static_cast<size_t>(sz));
  const size_t got = std::fread(buf.data(), 1, buf.size(), f);
  std::fclose(f);
  return got == buf.size();
}
}  // namespace

bool read_wav_f32(const std::string& path, WavData& out) {
  out = WavData{};
  std::vector<uint8_t> buf;
  if (!read_all(path, buf)) return false;
  if (!tag_eq(&buf[0], "RIFF") || !tag_eq(&buf[8], "WAVE")) return false;

  const Layout w = walk_chunks(buf);
  if (!w.have_fmt || w.data == nullptr || w.channels == 0 || w.rate == 0) return false;
  const size_t bytes_per = static_cast<size_t>(w.bits) / 8;
  if (bytes_per == 0) return false;
  const Decoder decode = decoder_for(w.fmt, w.bits);
  if (!decode) return false;  // unsupported format/bit-depth

  const size_t total = w.data_len / bytes_per;  // samples across all channels
  std::vector<float> s(total);
  for (size_t i = 0; i < total; ++i) s[i] = decode(w.data + i * bytes_per);

  out.channels = w.channels;
  out.sample_rate = static_cast<int>(w.rate);
  out.frames = s.size() / static_cast<size_t>(w.channels);
  out.samples = std::move(s);
  return true;
}
bool load_sample(const std::string& path, WavData& out) {
  if (read_wav_f32(path, out) && out.frames > 0) return true;
  std::fprintf(stderr, "warning: cannot load sample '%s'; using silence\n", path.c_str());
  return false;
}
}  // namespace ms::io
