#include "Converter.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>

#include <boost/nowide/utf/utf.hpp>

#ifdef USE_ENCRYPT_MODULE
#include "cryptopp/base64.h"

using namespace CryptoPP;
#endif

namespace Utilities
{
	namespace
	{
		template <typename Output, typename Input> auto convert_utf(const std::basic_string<Input>& value) -> std::basic_string<Output>
		{
			namespace utf = boost::nowide::utf;
			std::basic_string<Output> result;
			result.reserve(value.size());
			auto current = value.begin();
			while (current != value.end())
			{
				const auto first = current;
				auto code = utf::utf_traits<Input>::decode(current, value.end());
				if (code == utf::illegal || code == utf::incomplete)
				{
					// decode can consume the first valid character after an invalid sequence.
					if (current - first > 1 && utf::utf_traits<Input>::is_lead(current[-1]))
					{
						--current;
					}
					code = U'\ufffd';
				}
				utf::utf_traits<Output>::encode(code, std::back_inserter(result));
			}
			return result;
		}
	}

	auto Converter::split(const std::string& source, const std::string& token) -> std::vector<std::string>
	{
		if (source.empty())
		{
			return {};
		}
		if (token.empty())
		{
			return { source };
		}

		std::vector<std::string> result;
		for (auto part : std::views::split(source, token))
		{
			if (!part.empty())
			{
				result.emplace_back(part.begin(), part.end());
			}
		}
		return result;
	}

	auto Converter::replace(std::string& source, const std::string& token, const std::string& target) -> void { source = replace2(source, token, target); }

	auto Converter::replace2(const std::string& source, const std::string& token, const std::string& target) -> const std::string
	{
		if (source.empty() || token.empty())
		{
			return source;
		}

		std::string result;
		result.reserve(source.size());
		for (auto part : std::views::split(source, token))
		{
			if (part.begin() != source.begin())
			{
				result.append(target);
			}
			result.append(part.begin(), part.end());
		}
		return result;
	}

	// Keep the locale parameter for existing callers. Unicode encodings do not depend on the process locale.
	auto Converter::to_u32string(const std::u16string& value, std::locale) -> std::u32string { return convert_utf<char32_t>(value); }

	auto Converter::to_u32string(const std::wstring& value, std::locale) -> std::u32string { return convert_utf<char32_t>(value); }

	auto Converter::to_u32string(const std::string& value, std::locale) -> std::u32string { return convert_utf<char32_t>(value); }

	auto Converter::to_u16string(const std::u32string& value, std::locale) -> std::u16string { return convert_utf<char16_t>(value); }

	auto Converter::to_u16string(const std::wstring& value, std::locale) -> std::u16string { return convert_utf<char16_t>(value); }

	auto Converter::to_u16string(const std::string& value, std::locale) -> std::u16string { return convert_utf<char16_t>(value); }

	auto Converter::to_wstring(const std::u32string& value, std::locale) -> std::wstring { return convert_utf<wchar_t>(value); }

	auto Converter::to_wstring(const std::u16string& value, std::locale) -> std::wstring { return convert_utf<wchar_t>(value); }

	auto Converter::to_wstring(const std::string& value, std::locale) -> std::wstring { return convert_utf<wchar_t>(value); }

	auto Converter::to_string(const std::u32string& value, std::locale) -> std::string { return convert_utf<char>(value); }

	auto Converter::to_string(const std::u16string& value, std::locale) -> std::string { return convert_utf<char>(value); }

	auto Converter::to_string(const std::wstring& value, std::locale) -> std::string { return convert_utf<char>(value); }

	auto Converter::to_array(const std::u32string& value) -> std::vector<uint8_t> { return to_array(to_string(value)); }

	auto Converter::to_array(const std::u16string& value) -> std::vector<uint8_t> { return to_array(to_string(value)); }

	auto Converter::to_array(const std::wstring& value) -> std::vector<uint8_t> { return to_array(to_string(value)); }

	auto Converter::to_array(const std::string& value) -> std::vector<uint8_t> { return { value.begin(), value.end() }; }

	auto Converter::to_u32string(const std::vector<uint8_t>& value) -> std::u32string { return to_u32string(to_string(value)); }

	auto Converter::to_u16string(const std::vector<uint8_t>& value) -> std::u16string { return to_u16string(to_string(value)); }

	auto Converter::to_wstring(const std::vector<uint8_t>& value) -> std::wstring { return to_wstring(to_string(value)); }

	auto Converter::to_string(const std::vector<uint8_t>& value) -> std::string
	{
		constexpr std::array<uint8_t, 3> bom{ 0xef, 0xbb, 0xbf };
		auto first = value.begin();
		if (std::ranges::equal(value | std::views::take(bom.size()), bom))
		{
			first += bom.size();
		}
		return { first, value.end() };
	}

#ifdef USE_ENCRYPT_MODULE
	auto Converter::from_base64(const std::string& value) -> std::vector<uint8_t>
	{
		if (value.empty())
		{
			return std::vector<uint8_t>();
		}

		std::string encoded;
		StringSource(value.data(), true, new Base64Decoder(new StringSink(encoded)));

		return std::vector<uint8_t>(encoded.data(), encoded.data() + encoded.size());
	}

	auto Converter::to_base64(const std::vector<uint8_t>& value) -> std::string
	{
		if (value.empty())
		{
			return std::string();
		}

		std::string decoded;
		StringSource(value.data(), value.size(), true, new Base64Encoder(new StringSink(decoded)));

		return decoded;
	}
#endif
}
