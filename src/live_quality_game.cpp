#include "live_quality_game.hpp"
#include "code_scan.hpp"
#include "script_hook.hpp"
#include "win_util.hpp"
#include <optional>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <wincrypt.h>
#include <cstdio>
#include <cstddef>

namespace rdr2max::quality
{
	namespace
	{
		using Bytes = uint8_t;
		// PC 1.0.1491.50. All addresses are relative to RDR2.exe.
		constexpr size_t serviceSlot = 0x3ebdee8, serviceObject = 0x3efb0e0;
		constexpr size_t serviceVtable = 0x3326620, systemVtable = 0x3326488;
		constexpr size_t resolveField = 0x2c749b8;
		constexpr size_t resolveGroup = 0x2c736f4, groupsEqual = 0x2c66a00, applyGroup = 0x2c665c8;
		constexpr size_t settingsSnapshot = 0x3eb9570, rendererGrassLod = 0x3a8ec3c;
		constexpr size_t grassShadowOffset = 0x34, rendererGrassShadow = 0x4a421a8;
		constexpr size_t notifyCategory = 0x2c7d034, notifySettings = 0x2c65d28;
		constexpr size_t dataOffset = 0xb0, phaseOffset = 0x2c8, lockOffset = 0x3b8;
		constexpr uint32_t idle = 10, systemKey = 0x8c463422;
		// 0x20b7f8 copies this prefix as plain bytes. The string at +0x168
		// owns a heap allocation and must stay with its original object.
		using ScalarBlock = std::array<Bytes, 0x168>;

		struct Path
		{
			uint32_t *data = keys;
			uint64_t count = 1;
			uint32_t keys[24] = {systemKey};
			uint32_t used = 1, padding = 0;
		};
		static_assert(offsetof(Path, used) == 0x70);

		template<class T>
		T read(const Bytes *address)
		{
			T value;
			std::memcpy(&value, address, sizeof(value));
			return value;
		}

		template<size_t N>
		bool signature(const Bytes *address, const char (&expected)[N])
		{
			Bytes bytes[N-1];
			SIZE_T received = 0;
			return ReadProcessMemory(GetCurrentProcess(), address, bytes, sizeof(bytes), &received)
				&& received == sizeof(bytes) && std::memcmp(bytes, expected, sizeof(bytes)) == 0;
		}

		// Permit metadata-only game updates. Hash the PE headers and all mapped
		// file sections except version/icon resources. The loader timestamp,
		// checksum, certificate directory and appended signature can change.
		// A different code, layout, import or relocation byte rejects the build.
		bool matches_program_fingerprint(std::istream &file)
		{
			constexpr std::array<uint8_t,32> known = {
				0x24,0x7e,0x8e,0xef,0xc3,0x9a,0xbf,0x9b,0x24,0x55,0xcb,0xc8,0x4d,0x0d,0xd7,0x32,
				0xeb,0x8e,0x89,0x64,0x7d,0x7e,0xd1,0xe6,0xa5,0x2e,0x0d,0x7f,0x95,0xc3,0xf9,0x72
			};
			std::array<uint8_t, 0x600> header{};
			if (!file.read(reinterpret_cast<char *>(header.data()), header.size())) return false;
			// These exact header offsets/section boundaries are included in the
			// digest. A PE using another layout cannot match this fingerprint.
			std::fill_n(header.data() + 0x1a8, 4, 0);
			std::fill_n(header.data() + 0x1f8, 4, 0);
			std::fill_n(header.data() + 0x248, 8, 0);
			HCRYPTPROV provider = 0;
			if (!CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return false;
			HCRYPTHASH hash = 0;
			bool ok = CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) &&
				CryptHashData(hash, header.data(), static_cast<DWORD>(header.size()), 0);
			std::array<uint8_t, 16 * 1024> chunk;
			auto hash_range = [&](std::streamoff start, size_t length) {
				file.seekg(start);
				while (length)
				{
					const auto n = static_cast<DWORD>((std::min)(length, chunk.size()));
					if (!file.read(reinterpret_cast<char *>(chunk.data()), n) || !CryptHashData(hash, chunk.data(), n, 0))
						return false;
					length -= n;
				}
				return true;
			};
			// .rsrc occupies [0x40c0e00, 0x4122600). The last mapped
			// section ends at 0x5567600. The Authenticode overlay follows.
			ok = ok && hash_range(header.size(), 0x40c0e00 - header.size()) &&
				hash_range(0x4122600, 0x5567600 - 0x4122600);
			std::array<uint8_t,32> digest{};
			DWORD size = static_cast<DWORD>(digest.size());
			ok = ok && CryptGetHashParam(hash, HP_HASHVAL, digest.data(), &size, 0) && digest == known;
			if (hash) CryptDestroyHash(hash);
			CryptReleaseContext(provider, 0);
			return ok;
		}

		bool same_program_with_new_metadata(const std::wstring &path)
		{
			std::ifstream file(std::filesystem::path(path), std::ios::binary);
			return matches_program_fingerprint(file);
		}

		bool supported(const Bytes *base)
		{
			if (!code_scan::host_is_rdr2()) return false;
			const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
			const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + dos->e_lfanew);
			if (nt->OptionalHeader.SizeOfImage != 0x7397600) return false;
			static const bool known_build = [&] {
				const auto path = win::module_path(nullptr);
				return (nt->FileHeader.TimeDateStamp == 0x65eec92e &&
					win::file_version(path) == std::array<uint32_t,4>{1, 0, 1491, 50}) ||
					same_program_with_new_metadata(path);
			}();
			return known_build
				&& signature(base + resolveGroup, "\x40\x53\x48\x83\xec\x30\x48\x83\x7a\x08\x00\x49")
				&& signature(base + resolveField, "\x4c\x8b\x41\x30\x45\x33\xc9")
				&& signature(base + groupsEqual, "\x48\x89\x5c\x24\x10\x48\x89\x6c\x24\x18\x48\x89\x74\x24\x20\x57")
				&& signature(base + applyGroup, "\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18\x57")
				&& signature(base + 0x2c666b1, "\x48\x8b\xd6\x48\x8b\xcd\xe8\xec\x66\x01\x00")
				&& signature(base + notifySettings, "\x48\x83\xec\x38\x48\x8d\x51\x08\xc6\x44\x24\x20\x00")
				&& signature(base + notifyCategory, "\x48\x8b\xc4\x48\x89\x58\x08\x48\x89\x70\x10\x48\x89\x78")
				&& signature(base + 0xe5055c, "\x3b\x0d\x46\x1c\xbf\x03\x89\x0d\x40\x1c\xbf\x03")
				&& signature(base + 0x2122b3, "\xf3\x0f\x10\x87\x98\x00\x00\x00\xe8\x30\xdc\xc3\x00");
		}

		Values values(const Bytes *collection)
		{
			Values result{};
			for (size_t i = 0; i < result.size(); ++i)
				std::memcpy(&result[i], collection + fields[i].offset, width(fields[i]));
			return result;
		}

		void put_values(Bytes *collection, const Values &source)
		{
			for (size_t i = 0; i < source.size(); ++i)
				std::memcpy(collection + fields[i].offset, &source[i], width(fields[i]));
		}

		// Scope matches the game's own service tick (0x2c8976c) and renderer
		// completion (0x2c7d55c). Never suspend the fiber while holding this.
		struct ServiceLock
		{
			CRITICAL_SECTION *section;
			bool held;
			explicit ServiceLock(Bytes *service) :
				section(reinterpret_cast<CRITICAL_SECTION *>(service + lockOffset)),
				held(section->DebugInfo && TryEnterCriticalSection(section)) {}
			~ServiceLock() { if (held) LeaveCriticalSection(section); }
		};

		using Resolve = Bytes *(*)(Bytes *, const Path *, Bytes *);
		using ResolveField = Bytes *(*)(Bytes *, const uint32_t *);
		using Equal = bool (*)(Bytes *, Bytes *);
		using Apply = void (*)(Bytes *, const Path *, bool);

		struct Transaction
		{
			Bytes *base;
			Bytes *service;
			Path path;
			Bytes *active = nullptr, *staged = nullptr;
			ScalarBlock previous{}, submitted{};
			bool accepted = false, rolling_back = false;
			Values target{}, original{};
			std::string failure;
			ULONGLONG next_poll = 0;

			explicit Transaction(Bytes *game) : base(game), service(game + serviceObject) {}
			Transaction(const Transaction &) = delete;
			Transaction &operator=(const Transaction &) = delete;

			bool same_service() const
			{
				return read<Bytes *>(base + serviceSlot) == service &&
					read<Bytes *>(service) == base + serviceVtable;
			}

			bool valid_bindings(Bytes *system, Bytes *root) const
			{
				auto get = reinterpret_cast<Resolve>(base + resolveGroup);
				Path group;
				group.used = 2;
				group.count = 2;
				group.keys[1] = 0xbc098ed9;
				auto *graphics = get(service, &group, root);
				group.keys[1] = 0xd662dadd;
				auto *advanced = get(service, &group, root);
				if (!graphics || !advanced || read<Bytes *>(graphics) != base + 0x367d708 ||
					read<Bytes *>(advanced) != base + 0x367d7e8 ||
					read<Bytes *>(graphics + 0xa8) != system + 0x164 ||
					read<Bytes *>(advanced + 0xa8) != system + dataOffset) return false;

				for (const auto &field : fields)
				{
					uint32_t hash = 0;
					for (const char *p = field.name; *p; ++p)
					{
						hash += static_cast<uint8_t>(*p);
						hash += hash << 10;
						hash ^= hash >> 6;
					}
					hash += hash << 3;
					hash ^= hash >> 11;
					hash += hash << 15;
					auto *desc = reinterpret_cast<ResolveField>(base + resolveField)(
						field.offset < 0xb4 ? advanced : graphics, &hash);
					if (!desc) return false;
					const auto type = read<uint32_t>(desc + 0x60);
					const uint32_t expected = field.type == Type::Level ? 6 :
						field.type == Type::Slider ? 5 : field.type == Type::Toggle ? 4 : 2;
					// Index fields can be signed or unsigned 32-bit menu values.
					if (type != expected && !(field.type == Type::Index && type == 0)) return false;
				}
				return true;
			}

			bool resolve()
			{
				auto get = reinterpret_cast<Resolve>(base + resolveGroup);
				auto *a = get(service, &path, service + 8);
				auto *s = get(service, &path, service + 0xb8);
				if (!a || !s || a == s || read<Bytes *>(a) != base + systemVtable ||
					read<Bytes *>(s) != base + systemVtable) return false;
				if (accepted && (a != active || s != staged)) return false;
				if (!accepted && (!valid_bindings(a, service + 8) || !valid_bindings(s, service + 0xb8)))
					return false;
				active = a;
				staged = s;
				return true;
			}

			bool confirmed(const Values &requested) const
			{
				const auto *data = active + dataOffset;
				return values(data) == requested && values(base + settingsSnapshot) == requested
					&& read<uint32_t>(base + rendererGrassLod) == read<uint32_t>(data + 0x98)
					&& read<uint32_t>(base + rendererGrassShadow) == read<uint32_t>(data + grassShadowOffset);
			}

			void finish_grass_shadows(const Values &requested)
			{
				// At startup RDR2 accepts Ultra grass shadows from system.xml.
				// Its menu setter caps this value at High. Replay the normal
				// graphics category notification with the XML-supported value.
				for (size_t i = 0; i < requested.size(); ++i)
				{
					if (fields[i].offset != grassShadowOffset || requested[i] != 3) continue;
					auto *cell = active + dataOffset + grassShadowOffset;
					if (read<uint32_t>(cell) != 2) return;
					std::memcpy(cell, &requested[i], sizeof(uint32_t));
					using Notify = void (*)(Bytes *, Bytes *, int, bool, bool);
					reinterpret_cast<Notify>(base + notifyCategory)(service, active, 1, true, true);
					if (read<uint32_t>(base + rendererGrassShadow) != requested[i] ||
						read<uint32_t>(base + settingsSnapshot + grassShadowOffset) != requested[i])
					{
						// The game's display-settings update (0x239834) uses this
						// full notification when a category has no direct listener.
						using NotifyAll = void (*)(Bytes *);
						reinterpret_cast<NotifyAll>(base + notifySettings)(service);
					}
					return;
				}
			}

			void restore_staging(const Values *keep)
			{
				// If the stock settings UI has since modified the staging buffer,
				// it now owns it. Do not overwrite its current edit.
				auto *data = staged + dataOffset;
				if (std::memcmp(data, submitted.data(), submitted.size()) != 0) return;
				std::memcpy(data, previous.data(), previous.size());
				if (keep) put_values(data, *keep);
			}

			bool submit(const Values &requested, std::string &detail)
			{
				auto *data = staged + dataOffset;
				// Even outside the stock menu RDR2 may have different staged
				// display or AA settings. Start with the exact active values so
				// Apply cannot commit those unrelated options.
				std::memcpy(previous.data(), data, previous.size());
				std::memcpy(submitted.data(), active + dataOffset, submitted.size());
				std::memcpy(data, submitted.data(), submitted.size());
				auto equal = reinterpret_cast<Equal>(base + groupsEqual);
				if (!equal(active, staged))
				{
					restore_staging(nullptr);
					detail = "The game's graphics menu has a separate pending change";
					return false;
				}
				put_values(submitted.data(), requested);
				std::memcpy(data, submitted.data(), submitted.size());
				if (equal(active, staged))
				{
					restore_staging(nullptr);
					detail = "RDR2's settings menu did not recognize a live change";
					return false;
				}
				reinterpret_cast<Apply>(base + applyGroup)(service, &path, true);
				accepted = true;
				return true;
			}
			std::string mismatch(const Values &requested) const
			{
				const auto active_values = values(active + dataOffset);
				const auto renderer = values(base + settingsSnapshot);
				for (size_t i = 0; i < requested.size(); ++i)
				{
					if (active_values[i] != requested[i])
						return std::string("RDR2 retained a different active value for ") + fields[i].name;
					if (renderer[i] != requested[i])
						return std::string("The renderer snapshot differs for ") + fields[i].name;
				}
				return "The renderer grass LOD or grass shadows differ from the active setting";
			}
		};

		// This lives across script fiber restarts. Neither a queued Apply nor
		// its original staging data can safely be discarded in phase 8 or 9.
		std::optional<Transaction> transaction;
		enum class Result { Pending, Success, Failure };

		Result poll(Transaction &change, std::string &detail)
		{
			if (!change.same_service())
			{
				detail = "RDR2's graphics settings service is unavailable";
				return Result::Failure;
			}
			ServiceLock guard(change.service);
			if (!guard.held || read<uint32_t>(change.service + phaseOffset) != idle)
				return Result::Pending;
			if (!change.resolve())
			{
				detail = "RDR2's graphics settings objects changed or are unavailable";
				return Result::Failure;
			}
			if (!change.accepted)
			{
				change.original = values(change.active + dataOffset);
				if (!change.confirmed(change.target) && !change.submit(change.target, detail))
					return Result::Failure;
				if (read<uint32_t>(change.service + phaseOffset) != idle)
					return Result::Pending;
			}
			if (change.accepted) change.finish_grass_shadows(change.rolling_back ? change.original : change.target);
			if (change.rolling_back)
			{
				// The player's original staged buffer can differ even from the
				// original active settings. Restore it exactly on rollback.
				change.restore_staging(nullptr);
				detail = change.failure + (change.confirmed(change.original)
					? ". Restored the previous live settings." : ". Could not verify restoration of the previous live settings.");
				return Result::Failure;
			}
			if (change.confirmed(change.target))
			{
				if (change.accepted) change.restore_staging(&change.target);
				char verified[120];
				std::snprintf(verified, sizeof(verified), "%zu fields verified. Renderer grass LOD %.3g.",
					change.target.size(), static_cast<double>(read<float>(change.base + rendererGrassLod)));
				detail = verified;
				return Result::Success;
			}

			change.failure = change.mismatch(change.target);
			if (std::memcmp(change.staged + dataOffset, change.submitted.data(), change.submitted.size()) != 0)
			{
				detail = change.failure + ". RDR2's graphics menu took ownership of the edited settings.";
				return Result::Failure;
			}
			change.restore_staging(nullptr);
			if (change.confirmed(change.original))
			{
				detail = change.failure + ". The previous live settings are still active.";
				return Result::Failure;
			}
			std::string rollback_error;
			if (!change.submit(change.original, rollback_error))
			{
				detail = change.failure + ". Could not restore the previous live settings. " + rollback_error;
				return Result::Failure;
			}
			change.rolling_back = true;
			return Result::Pending;
		}
	}

	bool finishing_game_apply() { return transaction.has_value(); }

	bool finish_game_apply(std::string &detail, bool &applied)
	{
		applied = false;
		if (!transaction) return true;
		const auto now = GetTickCount64();
		if (now < transaction->next_poll) return false;
		transaction->next_poll = now + 100;
		const auto result = poll(*transaction, detail);
		if (result == Result::Pending) return false;
		applied = result == Result::Success;
		transaction.reset();
		return true;
	}

	bool apply_game(const Values &target, std::string &detail)
	{
		if (transaction)
		{
			detail = "RDR2 is still finishing the previous graphics change";
			return false;
		}
		auto *base = reinterpret_cast<Bytes *>(GetModuleHandleW(nullptr));
		if (!supported(base))
		{
			detail = "Live graphics switching requires the supported RDR2 PC executable (1.0.1491.50)";
			return false;
		}
		transaction.emplace(base);
		transaction->target = target;
		const auto deadline = GetTickCount64() + 30000;
		for (;;)
		{
			const auto result = poll(*transaction, detail);
			if (result != Result::Pending)
			{
				transaction.reset();
				return result == Result::Success;
			}
			if (GetTickCount64() >= deadline)
			{
				if (transaction->accepted)
					detail = "RDR2 is still applying the live settings. Waiting for renderer confirmation.";
				else
				{
					detail = "RDR2's graphics settings service stayed busy for 30 seconds";
					transaction.reset();
				}
				return false;
			}
			script_hook::wait(25);
		}
	}
}
