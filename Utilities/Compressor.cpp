#include "Compressor.h"

#include <algorithm>
#include <cstring>
#include <limits>

#include <lz4.h>

namespace Utilities
{
	auto Compressor::compression(const std::vector<uint8_t>& original_data, uint16_t block_bytes) -> std::expected<std::vector<uint8_t>, std::string>
	{
		if (original_data.empty())
		{
			return std::unexpected("the data field is empty.");
		}
		if (block_bytes == 0)
		{
			return std::unexpected("block size must be positive");
		}

		LZ4_stream_t stream;
		LZ4_resetStream(&stream);

		// Keep consecutive blocks non-contiguous so the decoder only needs the preceding block.
		const size_t stride = static_cast<size_t>(block_bytes) + 1;
		std::vector<char> source(2 * stride);
		size_t offset = 0;
		std::vector<char> buffer(LZ4_COMPRESSBOUND(block_bytes));
		std::vector<uint8_t> compressed_data;
		for (size_t index = 0; index < original_data.size();)
		{
			const int32_t original_size = static_cast<int32_t>(std::min<size_t>(block_bytes, original_data.size() - index));
			std::memcpy(source.data() + offset, original_data.data() + index, original_size);
			const int32_t compressed_size = LZ4_compress_fast_continue(&stream, source.data() + offset, buffer.data(), original_size, static_cast<int>(buffer.size()), 1);
			if (compressed_size <= 0)
			{
				return std::unexpected("cannot compress data");
			}

			const int32_t header[] = { original_size, compressed_size };
			const auto* bytes = reinterpret_cast<const uint8_t*>(header);
			compressed_data.insert(compressed_data.end(), bytes, bytes + sizeof(header));
			compressed_data.insert(compressed_data.end(), buffer.data(), buffer.data() + compressed_size);

			index += original_size;
			offset = stride - offset;
		}
		return compressed_data;
	}

	auto Compressor::decompression(const std::vector<uint8_t>& compressed_data, uint16_t block_bytes) -> std::expected<std::vector<uint8_t>, std::string>
	{
		return decompression(compressed_data, block_bytes, std::numeric_limits<size_t>::max());
	}

	auto Compressor::decompression(const std::vector<uint8_t>& compressed_data, uint16_t block_bytes, size_t max_output_bytes)
		-> std::expected<std::vector<uint8_t>, std::string>
	{
		if (compressed_data.empty())
		{
			return std::unexpected("the data field is empty.");
		}
		if (block_bytes == 0)
		{
			return std::unexpected("block size must be positive");
		}

		LZ4_streamDecode_t stream;
		LZ4_setStreamDecode(&stream, nullptr, 0);
		const size_t stride = static_cast<size_t>(block_bytes) + 1;
		std::vector<char> target(2 * stride);
		size_t offset = 0;
		std::vector<uint8_t> decompressed_data;
		for (size_t index = 0; index < compressed_data.size();)
		{
			int32_t header[2];
			if (compressed_data.size() - index < sizeof(header))
			{
				return std::unexpected("incomplete compressed block header");
			}
			std::memcpy(header, compressed_data.data() + index, sizeof(header));
			index += sizeof(header);
			const auto [original_size, compressed_size] = header;
			if (original_size <= 0 || original_size > block_bytes || compressed_size <= 0 || compressed_size > LZ4_COMPRESSBOUND(original_size)
				|| static_cast<size_t>(compressed_size) > compressed_data.size() - index)
			{
				return std::unexpected("invalid compressed block length");
			}

			if (static_cast<size_t>(original_size) > max_output_bytes - decompressed_data.size())
			{
				return std::unexpected("decompressed data exceeds size limit");
			}

			const auto* source = reinterpret_cast<const char*>(compressed_data.data() + index);
			auto* buffer = target.data() + offset;
			if (LZ4_decompress_safe_continue(&stream, source, buffer, compressed_size, original_size) != original_size)
			{
				return std::unexpected("cannot decompress block to its declared size");
			}
			decompressed_data.insert(decompressed_data.end(), buffer, buffer + original_size);
			index += compressed_size;
			offset = stride - offset;
		}
		return decompressed_data;
	}
} // namespace Utilities
