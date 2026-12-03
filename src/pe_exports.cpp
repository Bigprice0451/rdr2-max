#include "pe_exports.hpp"
#include <cstring>

namespace rdr2max::pe
{
	namespace
	{
		// Offsets from the PE/COFF specification.
		constexpr size_t kDosLfanew = 0x3C;
		constexpr size_t kFileHeaderSize = 20;
		constexpr size_t kOptMagic = 0;
		constexpr size_t kOptSizeOfImage = 56;
		constexpr size_t kOptNumberOfRvaAndSizes = 108;
		constexpr size_t kOptDataDirectories = 112;
		constexpr uint16_t kMagicPe32Plus = 0x20B;

		constexpr size_t kExpNumberOfFunctions = 20;
		constexpr size_t kExpNumberOfNames = 24;
		constexpr size_t kExpAddressOfFunctions = 28;
		constexpr size_t kExpAddressOfNames = 32;
		constexpr size_t kExpAddressOfNameOrdinals = 36;
		constexpr size_t kExportDirectorySize = 40;

		constexpr size_t kImportDirectoryIndex = 1;
		constexpr size_t kDataDirectoryEntrySize = 8;
		constexpr size_t kImpOriginalFirstThunk = 0;
		constexpr size_t kImpName = 12;
		constexpr size_t kImpFirstThunk = 16;
		constexpr size_t kImportDescriptorSize = 20;
		constexpr uint64_t kOrdinalFlag = 1ull << 63;
		constexpr size_t kMaxImportDescriptors = 4096;
		constexpr size_t kMaxThunks = 65536;

		template <typename T>
		T read(const uint8_t *p)
		{
			T value;
			std::memcpy(&value, p, sizeof(T));
			return value;
		}

		// Returns the optional header, or nullptr.
		const uint8_t *optional_header(const uint8_t *base)
		{
			if (base == nullptr || base[0] != 'M' || base[1] != 'Z')
				return nullptr;
			const uint32_t lfanew = read<uint32_t>(base + kDosLfanew);
			if (lfanew == 0 || lfanew > 4096)
				return nullptr;
			const uint8_t *nt = base + lfanew;
			if (std::memcmp(nt, "PE\0\0", 4) != 0)
				return nullptr;
			const uint8_t *opt = nt + 4 + kFileHeaderSize;
			if (read<uint16_t>(opt + kOptMagic) != kMagicPe32Plus)
				return nullptr;
			return opt;
		}

		bool in_image(uint64_t rva, uint64_t length, uint32_t size)
		{
			return rva + length <= size && rva + length >= rva;
		}

		// Zero-terminated string at `rva` equals `text` (optionally ignoring
		// ASCII case), without reading past the image.
		bool string_at_equals(const uint8_t *base, uint32_t size, uint32_t rva, std::string_view text, bool ignore_case)
		{
			if (!in_image(rva, text.size() + 1, size))
				return false;
			const char *s = reinterpret_cast<const char *>(base + rva);
			for (size_t i = 0; i < text.size(); ++i)
			{
				char a = s[i], b = text[i];
				if (ignore_case)
				{
					if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
					if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
				}
				if (a != b)
					return false;
			}
			return s[text.size()] == '\0';
		}
	}

	uint32_t image_size(const uint8_t *base)
	{
		const uint8_t *opt = optional_header(base);
		return opt ? read<uint32_t>(opt + kOptSizeOfImage) : 0;
	}

	std::optional<ExportSlot> find_export(uint8_t *base, std::string_view name)
	{
		const uint8_t *opt = optional_header(base);
		if (opt == nullptr)
			return std::nullopt;
		const uint32_t size = read<uint32_t>(opt + kOptSizeOfImage);
		if (read<uint32_t>(opt + kOptNumberOfRvaAndSizes) < 1)
			return std::nullopt;

		const uint32_t dir_rva = read<uint32_t>(opt + kOptDataDirectories);
		const uint32_t dir_size = read<uint32_t>(opt + kOptDataDirectories + 4);
		if (dir_rva == 0 || !in_image(dir_rva, kExportDirectorySize, size))
			return std::nullopt;

		const uint8_t *dir = base + dir_rva;
		const uint32_t function_count = read<uint32_t>(dir + kExpNumberOfFunctions);
		const uint32_t name_count = read<uint32_t>(dir + kExpNumberOfNames);
		const uint32_t functions_rva = read<uint32_t>(dir + kExpAddressOfFunctions);
		const uint32_t names_rva = read<uint32_t>(dir + kExpAddressOfNames);
		const uint32_t ordinals_rva = read<uint32_t>(dir + kExpAddressOfNameOrdinals);
		if (!in_image(functions_rva, uint64_t(function_count) * 4, size) ||
			!in_image(names_rva, uint64_t(name_count) * 4, size) ||
			!in_image(ordinals_rva, uint64_t(name_count) * 2, size))
			return std::nullopt;

		for (uint32_t i = 0; i < name_count; ++i)
		{
			const uint32_t name_rva = read<uint32_t>(base + names_rva + i * 4);
			if (!in_image(name_rva, name.size() + 1, size))
				continue;
			const char *export_name = reinterpret_cast<const char *>(base + name_rva);
			if (std::memcmp(export_name, name.data(), name.size()) != 0 || export_name[name.size()] != '\0')
				continue;

			const uint16_t ordinal_index = read<uint16_t>(base + ordinals_rva + i * 2);
			if (ordinal_index >= function_count)
				return std::nullopt;

			ExportSlot slot;
			slot.function_rva = reinterpret_cast<uint32_t *>(base + functions_rva + ordinal_index * 4);
			slot.rva = read<uint32_t>(reinterpret_cast<const uint8_t *>(slot.function_rva));
			// The loader treats an RVA inside the export directory as a forwarder string.
			slot.is_forwarder = slot.rva >= dir_rva && slot.rva < uint64_t(dir_rva) + dir_size;
			return slot;
		}
		return std::nullopt;
	}

	uint64_t *find_import(uint8_t *base, std::string_view dll, std::string_view function)
	{
		const uint8_t *opt = optional_header(base);
		if (opt == nullptr)
			return nullptr;
		const uint32_t size = read<uint32_t>(opt + kOptSizeOfImage);
		if (read<uint32_t>(opt + kOptNumberOfRvaAndSizes) <= kImportDirectoryIndex)
			return nullptr;

		const uint32_t dir_rva = read<uint32_t>(opt + kOptDataDirectories + kImportDirectoryIndex * kDataDirectoryEntrySize);
		if (dir_rva == 0)
			return nullptr;

		for (size_t d = 0; d < kMaxImportDescriptors; ++d)
		{
			const uint64_t desc_rva = uint64_t(dir_rva) + d * kImportDescriptorSize;
			if (!in_image(desc_rva, kImportDescriptorSize, size))
				return nullptr;
			const uint8_t *desc = base + desc_rva;
			const uint32_t name_rva = read<uint32_t>(desc + kImpName);
			const uint32_t lookup_rva = read<uint32_t>(desc + kImpOriginalFirstThunk);
			const uint32_t iat_rva = read<uint32_t>(desc + kImpFirstThunk);
			if (name_rva == 0 && iat_rva == 0)
				return nullptr; // terminating all-zero descriptor
			if (lookup_rva == 0 || !string_at_equals(base, size, name_rva, dll, true))
				continue;

			for (size_t t = 0; t < kMaxThunks; ++t)
			{
				const uint64_t lookup_entry_rva = uint64_t(lookup_rva) + t * 8;
				const uint64_t iat_entry_rva = uint64_t(iat_rva) + t * 8;
				if (!in_image(lookup_entry_rva, 8, size) || !in_image(iat_entry_rva, 8, size))
					break;
				const uint64_t entry = read<uint64_t>(base + lookup_entry_rva);
				if (entry == 0)
					break;
				if ((entry & kOrdinalFlag) != 0 || entry > 0xFFFFFFFFull)
					continue;
				// Hint/name entry: 2-byte hint, then the name.
				if (string_at_equals(base, size, static_cast<uint32_t>(entry) + 2, function, false))
					return reinterpret_cast<uint64_t *>(base + iat_entry_rva);
			}
		}
		return nullptr;
	}
}
