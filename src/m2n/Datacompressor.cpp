#include "Datacompressor.hpp"

#include <lz4.h>
#include <lz4hc.h>
#include <lzma.h>
#include <zlib.h>
#include <zstd.h>

#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace precice {
namespace compression {

// Reinterprets a double array as a raw byte buffer for passing to the codec APIs.
static std::vector<uint8_t> toBytes(const double *data, size_t count)
{
  std::vector<uint8_t> buf(count * sizeof(double));
  std::memcpy(buf.data(), data, buf.size());
  return buf;
}

// Prints a single-line compression summary to stdout when logStats is enabled.
static void logStats(const std::string &tag,
                     size_t orig, size_t comp,
                     double ratio, double ms)
{
  std::ostringstream oss;
  oss << "[preCICE::compression] " << tag
      << "  original=" << orig << " B"
      << "  compressed=" << comp << " B"
      << "  ratio=" << ratio << "x"
      << "  time=" << ms << " ms";
  std::cout << oss.str() << "\n";
}

DataCompressor::DataCompressor(const CompressorConfig &cfg)
    : _cfg(cfg) {}

// Dispatches to the configured codec. Initialises all result fields up front so
// the threshold early-return and the NONE/default paths always return a valid struct.
CompressionResult DataCompressor::compress(const std::vector<uint8_t> &input) const
{
  CompressionResult r;
  r.originalSize   = input.size();
  r.compressedSize = input.size();
  r.ratio          = 1.0;
  r.compressionMs  = 0.0;

  if (input.size() < _cfg.thresholdBytes) {
    // Below threshold — skip compression, return raw data unchanged
    r.data = input;
    return r;
  }

  switch (_cfg.codec) {
  case Codec::ZSTD:
    r = compressZstd(input);
    break;
  case Codec::LZ4:
    r = compressLz4(input);
    break;
  case Codec::LZMA:
    r = compressLzma(input);
    break;
  case Codec::ZLIB:
    r = compressZlib(input);
    break;
  case Codec::NONE:
  default:
    r.data = input; // ratio/compressedSize/compressionMs already defaulted above
    break;
  }

  if (_cfg.logStats)
    logStats(codecName(_cfg.codec), r.originalSize, r.compressedSize, r.ratio, r.compressionMs);

  return r;
}

// Dispatches decompression to the configured codec. The caller must pass the
// original uncompressed size — it is not stored inside the compressed buffer.
DecompressionResult DataCompressor::decompress(const std::vector<uint8_t> &input,
                                               size_t                      originalSize) const
{
  switch (_cfg.codec) {
  case Codec::ZSTD:
    return decompressZstd(input, originalSize);
  case Codec::LZ4:
    return decompressLz4(input, originalSize);
  case Codec::LZMA:
    return decompressLzma(input, originalSize);
  case Codec::ZLIB:
    return decompressZlib(input, originalSize);
  case Codec::NONE:
  default: {
    DecompressionResult r;
    r.data            = input;
    r.decompressionMs = 0.0;
    return r;
  }
  }
}

// Converts the double array to a byte buffer then delegates to compress().
CompressionResult DataCompressor::compressDoubles(const double *data, size_t count) const
{
  return compress(toBytes(data, count));
}

// Decompresses to raw bytes then reinterprets the result as a double array.
std::vector<double> DataCompressor::decompressDoubles(const std::vector<uint8_t> &input,
                                                      size_t                      originalCount) const
{
  auto                result = decompress(input, originalCount * sizeof(double));
  std::vector<double> out(originalCount);
  std::memcpy(out.data(), result.data.data(), originalCount * sizeof(double));
  return out;
}

// Maps a Codec enum value to its lowercase string name for logging purposes.
std::string DataCompressor::codecName(Codec c)
{
  switch (c) {
  case Codec::ZSTD:
    return "zstd";
  case Codec::LZ4:
    return "lz4";
  case Codec::LZMA:
    return "lzma";
  case Codec::ZLIB:
    return "zlib";
  case Codec::NONE:
    return "none";
  default:
    return "unknown";
  }
}

CompressionResult DataCompressor::compressZstd(const std::vector<uint8_t> &in) const
{
  CompressionResult r;
  r.originalSize = in.size();

  size_t bound = ZSTD_compressBound(in.size());
  r.data.resize(bound);

  size_t compSize = 0;
  double ms       = timeMs([&] {
    compSize = ZSTD_compress(r.data.data(), bound, in.data(), in.size(), _cfg.level);
  });

  if (ZSTD_isError(compSize))
    throw std::runtime_error(std::string("ZSTD compress error: ") + ZSTD_getErrorName(compSize));

  r.data.resize(compSize);
  r.compressedSize = compSize;
  r.ratio          = static_cast<double>(r.originalSize) / compSize;
  r.compressionMs  = ms;
  return r;
}

DecompressionResult DataCompressor::decompressZstd(const std::vector<uint8_t> &in,
                                                   size_t                      orig) const
{
  DecompressionResult r;
  r.data.resize(orig);
  double ms         = timeMs([&] {
    size_t ret = ZSTD_decompress(r.data.data(), orig, in.data(), in.size());
    if (ZSTD_isError(ret))
      throw std::runtime_error(std::string("ZSTD decompress error: ") + ZSTD_getErrorName(ret));
  });
  r.decompressionMs = ms;
  return r;
}

CompressionResult DataCompressor::compressLz4(const std::vector<uint8_t> &in) const
{
  CompressionResult r;
  r.originalSize = in.size();

  int bound = LZ4_compressBound(static_cast<int>(in.size()));
  r.data.resize(static_cast<size_t>(bound));

  int    compSize = 0;
  double ms       = timeMs([&] {
    compSize = LZ4_compress_HC(
        reinterpret_cast<const char *>(in.data()),
        reinterpret_cast<char *>(r.data.data()),
        static_cast<int>(in.size()),
        bound,
        _cfg.level > 0 ? _cfg.level : LZ4HC_CLEVEL_DEFAULT);
  });

  if (compSize <= 0)
    throw std::runtime_error("LZ4 compress error");

  r.data.resize(static_cast<size_t>(compSize));
  r.compressedSize = static_cast<size_t>(compSize);
  r.ratio          = static_cast<double>(r.originalSize) / compSize;
  r.compressionMs  = ms;
  return r;
}

DecompressionResult DataCompressor::decompressLz4(const std::vector<uint8_t> &in,
                                                  size_t                      orig) const
{
  DecompressionResult r;
  r.data.resize(orig);
  double ms         = timeMs([&] {
    int ret = LZ4_decompress_safe(
        reinterpret_cast<const char *>(in.data()),
        reinterpret_cast<char *>(r.data.data()),
        static_cast<int>(in.size()),
        static_cast<int>(orig));
    if (ret < 0)
      throw std::runtime_error("LZ4 decompress error");
  });
  r.decompressionMs = ms;
  return r;
}

CompressionResult DataCompressor::compressLzma(const std::vector<uint8_t> &in) const
{
  CompressionResult r;
  r.originalSize = in.size();

  size_t bound = lzma_stream_buffer_bound(in.size());
  r.data.resize(bound);

  size_t outPos = 0;
  double ms     = timeMs([&] {
    lzma_ret ret = lzma_easy_buffer_encode(
        static_cast<uint32_t>(_cfg.level), LZMA_CHECK_CRC64, nullptr,
        in.data(), in.size(), r.data.data(), &outPos, bound);
    if (ret != LZMA_OK)
      throw std::runtime_error("LZMA compress error: " + std::to_string(ret));
  });

  r.data.resize(outPos);
  r.compressedSize = outPos;
  r.ratio          = static_cast<double>(r.originalSize) / outPos;
  r.compressionMs  = ms;
  return r;
}

DecompressionResult DataCompressor::decompressLzma(const std::vector<uint8_t> &in,
                                                   size_t                      orig) const
{
  DecompressionResult r;
  r.data.resize(orig);

  size_t   inPos = 0, outPos = 0;
  uint64_t memlimit = UINT64_MAX;

  double ms         = timeMs([&] {
    lzma_ret ret = lzma_stream_buffer_decode(
        &memlimit, 0, nullptr,
        in.data(), &inPos, in.size(),
        r.data.data(), &outPos, orig);
    if (ret != LZMA_OK)
      throw std::runtime_error("LZMA decompress error: " + std::to_string(ret));
  });
  r.decompressionMs = ms;
  return r;
}

CompressionResult DataCompressor::compressZlib(const std::vector<uint8_t> &in) const
{
  CompressionResult r;
  r.originalSize = in.size();

  uLongf bound   = compressBound(static_cast<uLong>(in.size()));
  uLongf destLen = bound;
  r.data.resize(static_cast<size_t>(bound));

  double ms = timeMs([&] {
    int ret = compress2(r.data.data(), &destLen,
                        in.data(), static_cast<uLong>(in.size()), _cfg.level);
    if (ret != Z_OK)
      throw std::runtime_error("ZLIB compress error: " + std::to_string(ret));
  });

  r.data.resize(static_cast<size_t>(destLen));
  r.compressedSize = static_cast<size_t>(destLen);
  r.ratio          = static_cast<double>(r.originalSize) / destLen;
  r.compressionMs  = ms;
  return r;
}

DecompressionResult DataCompressor::decompressZlib(const std::vector<uint8_t> &in,
                                                   size_t                      orig) const
{
  DecompressionResult r;
  r.data.resize(orig);

  uLongf destLen    = static_cast<uLongf>(orig);
  double ms         = timeMs([&] {
    int ret = uncompress(r.data.data(), &destLen,
                                 in.data(), static_cast<uLong>(in.size()));
    if (ret != Z_OK)
      throw std::runtime_error("ZLIB decompress error: " + std::to_string(ret));
  });
  r.decompressionMs = ms;
  return r;
}

} // namespace compression
} // namespace precice
