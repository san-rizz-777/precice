#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "Datacompressor.hpp"

namespace precice {
namespace m2n {

/**
 * Wraps DataCompressor for the m2n send/receive path.
 *
 * Each packed buffer is prefixed with a 9-byte header:
 *   [0]    uint8  — FLAG_COMPRESSED or FLAG_UNCOMPRESSED
 *   [1..8] uint64 — original size in bytes (little-endian)
 *
 * Dry-run mode (default): compression is performed to measure ratio and
 * populate stats, but the uncompressed payload is always transmitted.
 * Set dryRun = false to transmit compressed bytes for real.
 */
class M2NCompressor {
public:
  static constexpr uint8_t FLAG_COMPRESSED   = 0xC1;
  static constexpr uint8_t FLAG_UNCOMPRESSED = 0x00;
  static constexpr size_t  HEADER_SIZE       = 9;

  explicit M2NCompressor(const compression::CompressorConfig &cfg    = {},
                         bool                                 dryRun = true);

  // Serialises count doubles to a byte buffer, attempts compression, prepends
  // the 9-byte header, and returns the packet ready to hand to the comm backend.
  std::vector<uint8_t> pack(const double *data, size_t count);

  // Reads the header from a received buffer, decompresses if needed,
  // and returns the original doubles.
  std::vector<double> unpack(const std::vector<uint8_t> &buffer);

  // Returns true when this instance will only measure compression but not transmit it.
  bool isDryRun() const
  {
    return _dryRun;
  }

  struct Stats {
    size_t totalOriginalBytes   = 0;
    size_t totalCompressedBytes = 0; // actual bytes transmitted (raw in dry-run)
    size_t packCalls            = 0;
    size_t compressionSkipped   = 0; // calls where ratio was below the 1.05 threshold
    size_t dryRunSavingsBytes   = 0; // bytes that would have been saved in live mode
    double totalCompressionMs   = 0.0;
    double totalDecompressionMs = 0.0;

    // Ratio of bytes actually sent vs original. In dry-run this is always 1.0
    // because raw bytes are transmitted — use dryRunProjectedRatio() instead.
    double averageRatio() const
    {
      return totalCompressedBytes > 0
                 ? static_cast<double>(totalOriginalBytes) / totalCompressedBytes
                 : 1.0;
    }

    // Hypothetical ratio if compressed bytes had been transmitted instead of raw.
    // Use this during the dry-run phase to decide whether to enable live compression.
    double dryRunProjectedRatio() const
    {
      size_t wouldSend = totalOriginalBytes - dryRunSavingsBytes;
      return wouldSend > 0
                 ? static_cast<double>(totalOriginalBytes) / wouldSend
                 : 1.0;
    }

    // Prints a summary of all accumulated stats to stdout.
    void print() const;
  };

  const Stats &stats() const
  {
    return _stats;
  }
  void resetStats()
  {
    _stats = {};
  }

private:
  compression::DataCompressor _dc;
  Stats                       _stats;
  bool                        _dryRun;

  // Allocates a fresh packet (header + payload) to avoid in-place memmove aliasing.
  static std::vector<uint8_t> buildPacket(const std::vector<uint8_t> &payload,
                                          bool compressed, uint64_t origSize);

  // Reads the 9-byte header, decodes the original size, and returns the compression flag.
  static bool readHeader(const std::vector<uint8_t> &buf, uint64_t &origSize);
};

} // namespace m2n
} // namespace precice
