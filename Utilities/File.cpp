#include "File.h"

#include "Logger.h"
#include "Converter.h"
#include "Compressor.h"
#include "Generator.h"

#include <format>

#include <limits>
#include <stdexcept>
#include <filesystem>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace Utilities
{
	File::File(void) : file_path_(""), openmode_(std::ios_base::openmode()) {}

	File::File(const std::string& path, const std::ios_base::openmode& mode) : File(path, mode, std::locale("")) {}

	File::File(const std::string& path, const std::ios_base::openmode& mode, const std::locale& locale) : File()
	{
		auto result = open(path, mode, locale);
		if (!result)
		{
			Logger::handle().write(LogTypes::Error, result.error());
		}
	}

	File::~File(void) { close(); }

	auto File::open(const std::string& path, const std::ios_base::openmode& mode) -> std::expected<void, std::string> { return open(path, mode, std::locale("")); }

	auto File::open(const std::string& path, const std::ios_base::openmode& mode, const std::locale& locale) -> std::expected<void, std::string>
	{
		close();
		if (path.contains('\0'))
		{
			return std::unexpected("file path contains an embedded NUL byte");
		}
		file_path_ = path;
		openmode_ = mode;

		std::filesystem::path target_path(file_path_);
		if ((mode & (std::ios::out | std::ios::app)) && !target_path.parent_path().empty())
		{
			std::error_code error;
			std::filesystem::create_directories(target_path.parent_path(), error);
			if (error)
			{
				return std::unexpected(std::format("cannot create parent directory for {}: {}", file_path_, error.message()));
			}
		}

		stream_.open(file_path_, mode);

		if (!stream_.is_open())
		{
			std::error_code error;
			if (!std::filesystem::exists(file_path_, error) && !error)
			{
				return std::unexpected(std::format("there is no file : {}", file_path_));
			}

			return std::unexpected(std::format("cannot open file : {}", file_path_));
		}

		stream_.imbue(locale);

		return {};
	}

	auto File::write_bytes(const uint8_t* bytes, size_t size) -> std::expected<void, std::string>
	{
		if (!(openmode_ & (std::ios::out | std::ios::app)))
		{
			return std::unexpected(std::format("cannot write file by wrong openmode : {} -> {}", static_cast<int>(openmode_), file_path_));
		}

		if (!stream_.is_open())
		{
			return std::unexpected(std::format("cannot write file by unopened condition : {}", file_path_));
		}

		if (openmode_ & std::ios::in)
		{
			// A preceding read can leave eofbit and failbit set on a bidirectional stream.
			if (stream_.eof() && !stream_.bad())
			{
				stream_.clear();
			}
			stream_.seekp(0, std::ios::cur);
		}

		if (size != 0)
		{
			if (bytes == nullptr || size > static_cast<size_t>(std::numeric_limits<std::streamsize>::max()))
			{
				return std::unexpected("invalid byte buffer");
			}
			stream_.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(size));
		}
		stream_.flush();
		if (!stream_)
		{
			return std::unexpected(std::format("cannot write file: {}", file_path_));
		}
		return {};
	}

	auto File::write_bytes(const std::vector<uint8_t>& bytes) -> std::expected<void, std::string> { return write_bytes(bytes.data(), bytes.size()); }

	auto File::write_bytes(const std::deque<uint8_t>& bytes) -> std::expected<void, std::string> { return write_bytes(std::vector<uint8_t>(bytes.begin(), bytes.end())); }

	namespace
	{
		auto read_file_for_replacement(const std::string& path) -> std::expected<std::vector<uint8_t>, std::string>
		{
			std::error_code error;
			if (path.contains('\0') || !std::filesystem::is_regular_file(std::filesystem::symlink_status(path, error)))
			{
				return std::unexpected(std::format("cannot convert a non-regular file: {}", path));
			}
			File source;
			auto opened = source.open(path, std::ios::in | std::ios::binary);
			if (!opened)
			{
				return std::unexpected(opened.error());
			}
			return source.read_bytes();
		}

		template <typename Lines> auto write_text(File& file, const Lines& lines, bool append_newline) -> std::expected<void, std::string>
		{
			std::string text;
			for (const auto& line : lines)
			{
				text += line;
				if (append_newline)
				{
					text += '\n';
				}
			}
			return file.write_bytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
		}
	}

	auto File::write_lines(const std::deque<std::string>& lines, bool append_newline) -> std::expected<void, std::string>
	{
		return write_text(*this, lines, append_newline);
	}

	auto File::write_lines(const std::vector<std::string>& lines, bool append_newline) -> std::expected<void, std::string>
	{
		return write_text(*this, lines, append_newline);
	}

	auto File::read_bytes(void) -> std::expected<std::vector<uint8_t>, std::string>
	{
		if (!(openmode_ & std::ios::in))
		{
			return std::unexpected(std::format("cannot read file by wrong openmode : {} -> {}", static_cast<int>(openmode_), file_path_));
		}

		if (!stream_.is_open())
		{
			return std::unexpected(std::format("cannot read file by unopened condition : {}", file_path_));
		}

		stream_.clear();
		if (openmode_ & std::ios::binary)
		{
			// Callers may remove the original after a successful full read. Detect short reads and growth.
			stream_.seekg(0, std::ios::end);
			const std::streamoff length = stream_.tellg();
			if (length < 0 || static_cast<uintmax_t>(length) >= std::vector<uint8_t>{}.max_size())
			{
				return std::unexpected(std::format("invalid file size: {}", file_path_));
			}
			const auto size = static_cast<size_t>(length);
			auto bytes = read_bytes(0, size + 1);
			if (bytes && bytes->size() != size)
			{
				return std::unexpected(std::format("incomplete or changed file: {}", file_path_));
			}
			return bytes;
		}

		stream_.seekg(0, std::ios::beg);
		if (!stream_)
		{
			return std::unexpected(std::format("failed to seek file: {}", file_path_));
		}

		return std::vector<uint8_t>((std::istreambuf_iterator<char>(stream_)), std::istreambuf_iterator<char>());
	}

	auto File::read_bytes(size_t index, size_t size) -> std::expected<std::vector<uint8_t>, std::string>
	{
		if (!(openmode_ & std::ios::in))
		{
			return std::unexpected(std::format("cannot read file by wrong openmode : {} -> {}", static_cast<int>(openmode_), file_path_));
		}

		if (!stream_.is_open())
		{
			return std::unexpected(std::format("cannot read file by unopened condition : {}", file_path_));
		}

		if (size > static_cast<size_t>(std::numeric_limits<std::streamsize>::max()) || index > static_cast<size_t>(std::numeric_limits<std::streamoff>::max()))
		{
			return std::unexpected("invalid read range");
		}

		stream_.clear();
		stream_.seekg(static_cast<std::streamoff>(index), std::ios::beg);
		if (stream_.fail())
		{
			return std::unexpected(std::format("failed to seek position: {} in file: {}", index, file_path_));
		}

		std::vector<uint8_t> buffer(size);
		stream_.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(size));
		if (stream_.bad() || (stream_.fail() && !stream_.eof()))
		{
			return std::unexpected(std::format("cannot read file: {}", file_path_));
		}
		buffer.resize(stream_.gcount());

		return buffer;
	}

	auto File::read_lines(bool include_new_line) -> std::expected<std::deque<std::string>, std::string>
	{
		if (!(openmode_ & std::ios::in))
		{
			return std::unexpected(std::format("cannot read file by wrong openmode : {} -> {}", static_cast<int>(openmode_), file_path_));
		}

		if (!stream_.is_open())
		{
			return std::unexpected(std::format("cannot read file by unopened condition : {}", file_path_));
		}

		stream_.clear();
		// Compare stream positions so text-mode newline translation does not affect the check.
		stream_.seekg(0, std::ios::end);
		const auto end = stream_.tellg();
		stream_.seekg(0, std::ios::beg);
		if (end == std::streampos(-1) || !stream_)
		{
			return std::unexpected(std::format("failed to seek file: {}", file_path_));
		}

		std::string line;
		std::deque<std::string> file_lines;
		while (getline(stream_, line))
		{
			if (include_new_line)
			{
				line += "\n";
			}

			file_lines.push_back(line);
		}

		if (stream_.bad() || (stream_.fail() && !stream_.eof()))
		{
			return std::unexpected(std::format("cannot read file: {}", file_path_));
		}
		stream_.clear();
		if (stream_.tellg() != end)
		{
			return std::unexpected(std::format("incomplete or changed file: {}", file_path_));
		}
		return file_lines;
	}

	void File::close(void)
	{
		if (!stream_.is_open())
		{
			return;
		}

		stream_.flush();
		stream_.close();

		file_path_ = "";
	}

	auto File::replace(const std::string& path,
					   const std::function<std::expected<void, std::string>(File&)>& write,
					   std::ios_base::openmode mode,
					   const std::locale& locale) -> std::expected<void, std::string>
	{
		namespace fs = std::filesystem;
		if (path.empty() || path.contains('\0') || !write || (mode & ~(std::ios::out | std::ios::trunc | std::ios::binary)) != std::ios_base::openmode{})
		{
			return std::unexpected("invalid file replacement");
		}
		const fs::path target(path);
		std::error_code error;
		const auto status = fs::symlink_status(target, error);
		const bool existing = status.type() != fs::file_type::not_found;
		if (existing)
		{
			// A rename only requires a writable directory. Check access to the file itself as well.
			if (!fs::is_regular_file(status) || fs::hard_link_count(target, error) != 1 || !std::ofstream(target, std::ios::app))
			{
				return std::unexpected(std::format("cannot replace file: {}", path));
			}
		}

		struct PendingFile
		{
			File output;
			fs::path temporary;

			~PendingFile(void)
			{
				if (!temporary.empty())
				{
					output.close();
					std::error_code ignored;
					fs::remove(temporary, ignored);
				}
			}
		} pending;

		fs::path temporary;
		try
		{
			temporary = target.parent_path() / std::format(".{}.tmp", Generator::guid());
		}
		catch (const std::runtime_error& exception)
		{
			return std::unexpected(exception.what());
		}
		auto opened = pending.output.open(temporary.string(), std::ios::out | std::ios::noreplace | (mode & std::ios::binary), locale);
		if (!opened)
		{
			return opened;
		}
		pending.temporary = std::move(temporary);
		if (existing)
		{
#ifndef _WIN32
			struct stat original{}, replacement{};
			if (::lstat(target.c_str(), &original) != 0 || ::lstat(pending.temporary.c_str(), &replacement) != 0 || original.st_uid != replacement.st_uid
				|| original.st_gid != replacement.st_gid)
			{
				return std::unexpected(std::format("cannot preserve file owner and group for {}", path));
			}
#endif
			fs::permissions(pending.temporary, status.permissions() & fs::perms::all, error);
			if (error)
			{
				return std::unexpected(std::format("cannot preserve permissions for {}: {}", path, error.message()));
			}
		}

		auto written = write(pending.output);
		if (!written)
		{
			return written;
		}
		if (pending.output.file_path_ != pending.temporary.string())
		{
			return std::unexpected("replacement writer changed the output file");
		}
		pending.output.close();
		if (!pending.output.stream_)
		{
			return std::unexpected(std::format("cannot complete file: {}", path));
		}
		const auto current = fs::symlink_status(target, error);
		if (current.type() != status.type() || (existing && (current.permissions() != status.permissions() || fs::hard_link_count(target, error) != 1)))
		{
			return std::unexpected(std::format("destination changed while writing: {}", path));
		}
		fs::rename(pending.temporary, target, error);
		if (error)
		{
			return std::unexpected(std::format("cannot replace {}: {}", path, error.message()));
		}
		pending.temporary.clear();
		return {};
	}

	auto File::compression(const std::string& path, uint16_t block_bytes) -> std::expected<void, std::string>
	{
		auto read_data = read_file_for_replacement(path);
		if (!read_data)
		{
			return std::unexpected(read_data.error());
		}

		auto compressed_bytes = Compressor::compression(read_data.value(), block_bytes);
		if (!compressed_bytes)
		{
			return std::unexpected(std::format("cannot compress file : {}", compressed_bytes.error()));
		}

		return replace(path, [&compressed_bytes](File& output) { return output.write_bytes(*compressed_bytes); });
	}

	auto File::decompression(const std::string& path, uint16_t block_bytes) -> std::expected<void, std::string>
	{
		auto read_data = read_file_for_replacement(path);
		if (!read_data)
		{
			return std::unexpected(read_data.error());
		}

		auto decompressed_bytes = Compressor::decompression(read_data.value(), block_bytes);
		if (!decompressed_bytes)
		{
			return std::unexpected(std::format("cannot decompress file : {}", decompressed_bytes.error()));
		}

		return replace(path, [&decompressed_bytes](File& output) { return output.write_bytes(*decompressed_bytes); });
	}
}
