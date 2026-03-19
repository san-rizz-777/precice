#include "M2ncompressor.hpp"
#include <cstring>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace precice {
namespace m2n {

// Builds the outgoing packet by prepending the 9-byte header to the payload.
// Uses a fresh allocation rather than resizing in-place to avoid memmove aliasing.
std::vector<uint8_t> M2NCompressor::buildPacket(const std::vector<uint8_t> &payload,
                                                bool compressed, uint64_t origSize)
{
  std::vector<uint8_t> packet(HEADER_SIZE + payload.size());
  packet[0] = compressed ? FLAG_COMPRESSED : FLAG_UNCOMPRESSED;
  for (int i = 0; i < 8; ++i)
    packet[1 + i] = static_cast<uint8_t>((origSize >> (8 * i)) & 0xFF);
  if (!payload.empty())
    std::memcpy(packet.data() + HEADER_SIZE, payload.data(), payload.size());
  return packet;
}

// Parses the 9-byte header from a received buffer. Writes the original size into
// origSize and returns true if the payload is compressed, false if it is raw.
bool M2NCompressor::readHeader(const std::vector<uint8_t> &buf, uint64_t &origSize)
{
  if (buf.size() < HEADER_SIZE)
    throw std::runtime_error("M2NCompressor: buffer too small to contain header (" + std::to_string(buf.size()) + " < " + std::to_string(HEADER_SIZE) + ")");
  bool compressed = (buf[0] == FLAG_COMPRESSED);
  origSize        = 0;
  for (int i = 0; i < 8; ++i)
    origSize |= (static_cast<uint64_t>(buf[1 + i]) << (8 * i));
  return compressed;
}

M2NCompressor::M2NCompressor(const compression::CompressorConfig &cfg, bool dryRun)
    : _dc(cfg), _dryRun(dryRun) {}

// Serialises the double array, compresses it, and builds the outgoing packet.
// In dry-run mode the packet always carries raw bytes — compression runs only
// to populate ratio stats for the benchmarking phase.
std::vector<uint8_t> M2NCompressor::pack(const double *data, size_t count)
{
  const size_t origBytes = count * sizeof(double);
  _stats.packCalls++;
  _stats.totalOriginalBytes += origBytes;

  // Always compress even in dry-run — needed to populate ratio stats
  auto       result     = _dc.compressDoubles(data, count);
  const bool worthwhile = result.worthwhile();

  if (_dryRun) {
    // Dry-run: measure savings but always transmit raw bytes
    if (worthwhile) {
      _stats.dryRunSavingsBytes += (origBytes - result.compressedSize);
      _stats.totalCompressionMs += result.compressionMs;
    } else {
      _stats.compressionSkipped++;
    }
    _stats.totalCompressedBytes += origBytes;
    std::vector<uint8_t> rawPayload(origBytes);
    std::memcpy(rawPayload.data(), data, origBytes);
    return buildPacket(rawPayload, false, static_cast<uint64_t>(origBytes));
  }

  if (worthwhile) {
    _stats.totalCompressedBytes += result.compressedSize;
    _stats.totalCompressionMs += result.compressionMs;
    return buildPacket(result.data, true, static_cast<uint64_t>(origBytes));
  }

  // Compression not worth it — fall back to raw
  _stats.totalCompressedBytes += origBytes;
  _stats.compressionSkipped++;
  std::vector<uint8_t> rawPayload(origBytes);
  std::memcpy(rawPayload.data(), data, origBytes);
  return buildPacket(rawPayload, false, static_cast<uint64_t>(origBytes));
}

// Reads the header to detect whether the payload is compressed, strips the header,
// decompresses if needed, and returns the reconstructed double array.
std::vector<double> M2NCompressor::unpack(const std::vector<uint8_t> &buffer)
{
  uint64_t                   origSize   = 0;
  bool                       compressed = readHeader(buffer, origSize);
  const std::vector<uint8_t> payload(buffer.begin() + HEADER_SIZE, buffer.end());

  if (origSize % sizeof(double) != 0)
    throw std::runtime_error("M2NCompressor::unpack: origSize " + std::to_string(origSize) + " is not a multiple of sizeof(double)");

  const size_t count = origSize / sizeof(double);

  if (compressed) {
    auto result = _dc.decompress(payload, static_cast<size_t>(origSize));
    _stats.totalDecompressionMs += result.decompressionMs;
    if (result.data.size() < origSize)
      throw std::runtime_error("M2NCompressor::unpack: decompressed " + std::to_string(result.data.size()) + " B but expected " + std::to_string(origSize) + " B");
    std::vector<double> out(count);
    std::memcpy(out.data(), result.data.data(), origSize);
    return out;
  }

  if (payload.size() < origSize)
    throw std::runtime_error("M2NCompressor::unpack: payload " + std::to_string(payload.size()) + " B but header says " + std::to_string(origSize) + " B");
  std::vector<double> out(count);
  std::memcpy(out.data(), payload.data(), origSize);
  return out;
}

// Prints all accumulated stats to stdout. Call this at the end of a tutorial run
// to see the compression ratio and timing data gathered during the dry-run phase.
void M2NCompressor::Stats::print() const
{
  std::cout << std::fixed << std::setprecision(3)
            << "\n========== M2NCompressor Statistics ==========\n"
            << "  Pack calls             : " << packCalls << "\n"
            << "  Compression skipped    : " << compressionSkipped << "\n"
            << "  Total original         : " << totalOriginalBytes << " B\n"
            << "  Total sent             : " << totalCompressedBytes << " B\n"
            << "  Effective ratio        : " << averageRatio() << "x\n"
            << "  Dry-run savings        : " << dryRunSavingsBytes << " B"
            << "  (projected ratio " << dryRunProjectedRatio() << "x)\n"
            << "  Compress time total    : " << totalCompressionMs << " ms\n"
            << "  Decompress time total  : " << totalDecompressionMs << " ms\n"
            << "===============================================\n";
}

} // namespace m2n
} // namespace precice
