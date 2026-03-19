#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace precice {
namespace compression {

// Supported compression codecs. ZSTD is the default — best speed/ratio tradeoff.
// LZ4 is faster but compresses less. LZMA gives the best ratio but is slowest.
enum class Codec { NONE,
                   ZSTD,
                   LZ4,
                   LZMA,
                   ZLIB };

// Holds the output of a compression operation along with timing and ratio metrics.
struct CompressionResult {
  std::vector<uint8_t> data;
  size_t               originalSize   = 0;
  size_t               compressedSize = 0;
  double               ratio          = 1.0; // originalSize / compressedSize
  double               compressionMs  = 0.0;

  // Returns true only when compression saved more than 5% — avoids sending
  // a compressed buffer that's the same size or larger than the original.
  bool worthwhile() const
  {
    return ratio > 1.05;
  }
};

// Holds the output of a decompression operation along with timing.
struct DecompressionResult {
  std::vector<uint8_t> data;
  double               decompressionMs = 0.0;
};

// Configuration passed to DataCompressor at construction time.
// thresholdBytes: inputs smaller than this skip compression entirely.
// level: codec-specific compression effort (higher = slower but smaller output).
struct CompressorConfig {
  Codec  codec          = Codec::ZSTD;
  int    level          = 3;
  size_t thresholdBytes = 0;
  bool   logStats       = true;
};

// Compresses and decompresses raw byte buffers using the configured codec.
// All public methods are const — the compressor holds no mutable state.
class DataCompressor {
public:
  explicit DataCompressor(const CompressorConfig &cfg = {});

  // Compress a raw byte buffer. Returns data as-is if it is below thresholdBytes.
  CompressionResult compress(const std::vector<uint8_t> &input) const;

  // Decompress a buffer produced by compress(). The caller must supply the
  // original uncompressed size, which should be sent alongside the compressed data.
  DecompressionResult decompress(const std::vector<uint8_t> &input, size_t originalSize) const;

  // Convenience wrapper: reinterprets a double array as bytes then calls compress().
  CompressionResult compressDoubles(const double *data, size_t count) const;

  // Convenience wrapper: decompresses and reinterprets the result back to doubles.
  std::vector<double> decompressDoubles(const std::vector<uint8_t> &input, size_t originalCount) const;

  // Returns the active configuration.
  const CompressorConfig &config() const
  {
    return _cfg;
  }

  // Returns a human-readable name for the given codec (e.g. "zstd", "lz4").
  static std::string codecName(Codec c);

private:
  CompressorConfig _cfg;

  // Per-codec compress/decompress implementations. Each allocates its own
  // output buffer, calls the codec API, and fills a Result struct with
  // size, ratio, and timing information.
  CompressionResult compressZstd(const std::vector<uint8_t> &in) const;
  CompressionResult compressLz4(const std::vector<uint8_t> &in) const;
  CompressionResult compressLzma(const std::vector<uint8_t> &in) const;
  CompressionResult compressZlib(const std::vector<uint8_t> &in) const;

  DecompressionResult decompressZstd(const std::vector<uint8_t> &in, size_t orig) const;
  DecompressionResult decompressLz4(const std::vector<uint8_t> &in, size_t orig) const;
  DecompressionResult decompressLzma(const std::vector<uint8_t> &in, size_t orig) const;
  DecompressionResult decompressZlib(const std::vector<uint8_t> &in, size_t orig) const;

  // Executes fn() and returns the wall-clock time it took in milliseconds.
  template <typename Fn>
  static double timeMs(Fn &&fn)
  {
    auto t0 = std::chrono::high_resolution_clock::now();
    fn();
    auto t1 = std::chrono::high_resolution_clock::now();
    return std::chrono::duration<double, std::milli>(t1 - t0).count();
  }
};

} // namespace compression
} // namespace precice
