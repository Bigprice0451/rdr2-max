// Unit tests for the platform-independent parts of the addon.
// Usage: rdr2max_tests <tests/data dir> [path to fake_nvngx.dll]
#include "default_profile.hpp"
#include "ccd_pick.hpp"
#include "cloth_patch.hpp"
#include "hdr_mode.hpp"
#include "hunting_rules.hpp"
#include "intro_skip_rules.hpp"
#include "ngx_params.hpp"
#include "fullscreen_recovery.hpp"
#include "pattern.hpp"
#include "pe_exports.hpp"
#include "portable_file.hpp"
#include "rtss_cfg.hpp"
#include "save_library.hpp"
#include "save_slots.hpp"
#include "settings_xml.hpp"
#include "quality_fields.hpp"
#include "signatures.hpp"
#include "status.hpp"
#include "thumbnail.hpp"

#include <cmath>
#include <limits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace rdr2max;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                              \
	do                                                                           \
	{                                                                            \
		++g_checks;                                                              \
		if (!(cond))                                                             \
		{                                                                        \
			++g_failures;                                                        \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
		}                                                                        \
	} while (0)

static std::string read_text(const std::string &path)
{
	std::ifstream file(path, std::ios::binary);
	std::stringstream buffer;
	buffer << file.rdbuf();
	return buffer.str();
}


// ------------------------------------------------------------- cloth patch

#if defined(__x86_64__) && defined(__linux__)
#include <sys/mman.h>
// Runs `code` with rax = object and xmm0 = left, the state the game is in at
// the reset instruction, and returns once the cave jumps "back" (a ret).
static float run_cave(void *code, uint8_t *object, float left)
{
	float out = 0.0f;
	asm volatile(
		"sub $128, %%rsp\n\t"   // keep the caller's red zone intact
		"movss %[in], %%xmm0\n\t"
		"call *%[fn]\n\t"
		"movss %%xmm0, %[out]\n\t"
		"add $128, %%rsp\n\t"
		: [out] "=m"(out)
		: [in] "m"(left), [fn] "c"(code), "a"(object)
		: "xmm0", "memory", "cc");
	return out;
}
#endif

static void test_cloth_patch()
{
	using namespace cloth_patch;

	// The real bytes from RDR2.exe 1.0.1491.x (RDR2.exe+0x2d2762b), the
	// throttle code the signature was made from.
	static const uint8_t kGame[] = {
		0xf3, 0x0f, 0x10, 0x0d, 0x09, 0xc3, 0xc8, 0x02, 0x0f, 0x2f, 0x0d, 0x9e, 0x7e, 0x6a, 0x00, 0x73,
		0x08, 0xf3, 0x0f, 0x10, 0x0d, 0xb8, 0xc2, 0xc8, 0x02, 0x49, 0x8b, 0x06, 0xf3, 0x0f, 0x10, 0x80,
		0x18, 0x02, 0x00, 0x00, 0xf3, 0x0f, 0x5c, 0xc1, 0x0f, 0x2f, 0x05, 0x26, 0x7d, 0x5e, 0x00, 0x76,
		0x15, 0xf3, 0x0f, 0x11, 0x80, 0x18, 0x02, 0x00, 0x00, 0xf0, 0x81, 0x8f, 0x10, 0x02, 0x00, 0x00,
		0x00, 0x00, 0x10, 0x00, 0xeb, 0x0a, 0xc7, 0x80, 0x18, 0x02, 0x00, 0x00, 0xcf, 0xcc, 0xcc, 0x3c,
	};
	static_assert(sizeof(kGame) == kSignatureLength);
	const auto parsed = pattern::parse(kSignature);
	CHECK(parsed && parsed->bytes.size() == kSignatureLength);
	if (parsed)
	{
		std::vector<uint8_t> haystack(300, 0x90);
		std::copy(std::begin(kGame), std::end(kGame), haystack.begin() + 100);
		std::vector<size_t> hits;
		pattern::find_all(haystack.data(), haystack.size(), *parsed, hits, 4);
		CHECK(hits.size() == 1 && hits[0] == 100);
	}
	// The jbe (+0x15 from 0x31) and the jmp (+0x0a from 0x46) land on and after the reset.
	CHECK(0x31 + 0x15 == static_cast<int>(kResetOffset) && 0x46 + 0x0a == static_cast<int>(kResetOffset + kResetLength));
	CHECK(reset_field_offset(kGame + kResetOffset) == 0x218);
	uint8_t wrong[kResetLength];
	std::memcpy(wrong, kGame + kResetOffset, kResetLength);
	wrong[6] = 0x00; // different immediate
	CHECK(!reset_field_offset(wrong));

	// Stock rate vs patched rate (float model of both code paths).
	CHECK(model_steps(60, 10, false) == 300);  // stock: 30 per second at 60 fps
	CHECK(model_steps(92, 10, false) <= 310);  // ~31
	CHECK(model_steps(144, 10, false) <= 361); // ~36
	for (const double fps : { 60.0, 75.0, 92.0, 120.0, 144.0, 165.0, 240.0, 360.0 })
	{
		const int steps = model_steps(fps, 10, true);
		CHECK(steps >= 595 && steps <= 601); // 60 per second, never more than real time
	}
	CHECK(model_steps(45, 10, true) >= 449); // below 60 fps: every frame (the first one waits for the stock 25 ms)
	CHECK(model_steps(45, 10, false) == 225); // stock: every other frame there

	// Atomic windows.
	CHECK(atomic_window(0x1071, 5) && atomic_window(0x1071, 5)->start == 0x1070 && atomic_window(0x1071, 5)->size == 8);
	CHECK(atomic_window(0x1075, 5) && atomic_window(0x1075, 5)->start == 0x1070 && atomic_window(0x1075, 5)->size == 16);
	CHECK(!atomic_window(0x107d, 5));

	// Jump encoding and range.
	const auto jump = encode_jump(0x140000000, 0x140001000);
	CHECK(jump && (*jump)[0] == 0xE9 && (*jump)[1] == 0xFB && (*jump)[2] == 0x0F && (*jump)[3] == 0 && (*jump)[4] == 0);
	CHECK(!encode_jump(0x140000000, 0x240000000));

	uint8_t original[kResetLength];
	std::memcpy(original, kGame + kResetOffset, kResetLength);
	CHECK(!build_cave(0x10000, 0x10000 + 0x100000000ull, original, true));

#if defined(__x86_64__) && defined(__linux__)
	// Execute the cave for real: page = [cave | ... | ret at 0x800].
	void *page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(page != MAP_FAILED);
	if (page != MAP_FAILED)
	{
		auto *bytes = static_cast<uint8_t *>(page);
		const uint64_t base = reinterpret_cast<uint64_t>(page);
		bytes[0x800] = 0xC3; // "back": return to run_cave
		const auto cave = build_cave(base, base + 0x800, original, true);
		CHECK(cave && cave->size() == kCaveSize);
		if (cave)
		{
			std::memcpy(bytes, cave->data(), cave->size());
			alignas(16) uint8_t object[0x300] {};
			auto countdown = [&] { float f; std::memcpy(&f, object + 0x218, 4); return f; };

			// On: countdown = max(left + 1/60, 0).
			run_cave(bytes, object, -0.005f);
			CHECK(std::fabs(countdown() - (kStepSeconds - 0.005f)) < 1e-7f);
			run_cave(bytes, object, -0.5f);
			CHECK(countdown() == 0.0f);
			run_cave(bytes, object, std::numeric_limits<float>::quiet_NaN());
			CHECK(countdown() == 0.0f);

			// Off: the game's own instruction, countdown = 0.025.
			bytes[kCaveEnabledOffset] = 0;
			run_cave(bytes, object, -0.005f);
			uint32_t bits = 0;
			const float stock = countdown();
			std::memcpy(&bits, &stock, 4);
			CHECK(bits == 0x3CCCCCCF); // the game's immediate, byte for byte

			// The game's loop with the real cave: steps per second at 144 fps.
			bytes[kCaveEnabledOffset] = 1;
			float value = kStockInterval;
			std::memcpy(object + 0x218, &value, 4);
			int steps = 0;
			const float frame = 1.0f / 144.0f;
			for (int i = 0; i < 1440; ++i)
			{
				const float left = countdown() - frame;
				if (left > 0.0f)
				{
					std::memcpy(object + 0x218, &left, 4);
					continue;
				}
				run_cave(bytes, object, left);
				++steps;
			}
			CHECK(steps >= 595 && steps <= 601);
		}
		munmap(page, 4096);
	}
#endif
}

// ------------------------------------------------------------- intro skip

#if defined(__x86_64__) && defined(__linux__)
// Under the System V ABI the sixth integer argument is r9, which is where the
// stub puts rdi; rdi is also the first argument, so calling the stub with
// `marker` first must deliver `marker` sixth.
static uint64_t sixth_argument(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t f) { return f; }
#endif

static void test_intro_skip()
{
	using namespace intro_skip_rules;

	// The real bytes from RDR2.exe 1.0.1491.50 (RDR2.exe+0x298e7df), from
	// `test rsi,rsi` to the `je` after the call to BinkOpenWithOptions.
	static const uint8_t kGame[] = {
		0x48, 0x85, 0xf6, 0x48, 0x8d, 0x54, 0x24, 0x40, 0x48, 0x8b, 0xcf, 0x44, 0x8b, 0xc5, 0x48, 0x0f,
		0x45, 0xce, 0xff, 0x15, 0x81, 0x41, 0x6a, 0x03, 0x48, 0x89, 0x43, 0x08, 0x48, 0x85, 0xc0, 0x0f, 0x84,
	};
	const auto parsed = pattern::parse(kSignature);
	CHECK(parsed && parsed->bytes.size() == sizeof(kGame));
	if (parsed)
	{
		std::vector<uint8_t> haystack(200, 0xCC);
		std::copy(std::begin(kGame), std::end(kGame), haystack.begin() + 50);
		std::vector<size_t> hits;
		pattern::find_all(haystack.data(), haystack.size(), *parsed, hits, 4);
		CHECK(hits.size() == 1 && hits[0] == 50);
	}
	CHECK(call_slot_displacement(kGame + kCallOffset) == 0x036a4181);
	CHECK(!call_slot_displacement(kGame));

	const auto call = encode_call(0x140000000, 0x140001000);
	CHECK(call && (*call)[0] == 0xE8 && (*call)[1] == 0xFB && (*call)[2] == 0x0F && (*call)[5] == 0x90);
	CHECK(!encode_call(0x140000000, 0x240000000));

	CHECK(should_skip("common:/movies/rockstar_logos"));
	CHECK(!should_skip("common:/movies/RDR2_Launch_Standalone_Clean_4K"));
	CHECK(is_landing_video("COMMON:/MOVIES/rdr2_launch_standalone_clean_2k"));
	CHECK(!should_skip("common:/data/effects/bink/fxweather_rain"));
	CHECK(!should_skip(""));
	CHECK(looks_like_path("common:/movies/x", 256));
	const char binary[] = { 'B', 'K', '2', 0x01, 0 };
	CHECK(!looks_like_path(binary, sizeof(binary)));
	CHECK(!looks_like_path("nopath", 256));
	char unterminated[8];
	std::memset(unterminated, 'a', sizeof(unterminated));
	unterminated[2] = '/';
	CHECK(!looks_like_path(unterminated, sizeof(unterminated)));

	StartupWindow window;
	CHECK(!window.open(0));
	window.start(1000);
	CHECK(window.open(1000) && window.open(1000 + kMaxStartupMs - 1) && !window.open(1000 + kMaxStartupMs));
	window.close();
	CHECK(!window.open(2000));
	CHECK(!plausible_frame_count(0) && !plausible_frame_count(1) && plausible_frame_count(300));

#if defined(__x86_64__) && defined(__linux__)
	// Execute the stub for real.
	void *page = mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(page != MAP_FAILED);
	if (page != MAP_FAILED)
	{
		const auto stub = build_stub(reinterpret_cast<uint64_t>(&sixth_argument));
		std::memcpy(page, stub.data(), stub.size());
		const auto fn = reinterpret_cast<uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)>(page);
		CHECK(fn(0x1234567890ull, 2, 3, 4, 5, 6) == 0x1234567890ull);
		munmap(page, 4096);
	}
#endif
}

// ------------------------------------------------------------------ pattern

static void test_pattern()
{
	const auto parsed = pattern::parse("C6 05 ? ?? 01");
	CHECK(parsed && parsed->bytes.size() == 5);
	CHECK(parsed && parsed->must_match[0] && !parsed->must_match[2] && !parsed->must_match[3]);
	CHECK(!pattern::parse(""));
	CHECK(!pattern::parse("C6 0"));
	CHECK(!pattern::parse("GG"));

	for (const auto &sig : signatures::kLetterboxSwitches)
	{
		const auto p = pattern::parse(sig.pattern);
		CHECK(p.has_value());
		CHECK(p && sig.immediate_offset < p->bytes.size());
		CHECK(p && p->must_match[sig.immediate_offset] && p->bytes[sig.immediate_offset] == sig.original);
	}

	// Synthetic "code" with the enable-switch instruction embedded once.
	std::vector<uint8_t> code(64, 0x90);
	const uint8_t insn[] = { 0xC6, 0x05, 0x11, 0x22, 0x33, 0x44, 0x01, 0x77, 0x07, 0x40, 0x88, 0x3D, 0xAA, 0xBB, 0xCC, 0xDD };
	std::memcpy(code.data() + 20, insn, sizeof(insn));
	const auto p = pattern::parse(signatures::kLetterboxSwitches[0].pattern);
	std::vector<size_t> hits;
	pattern::find_all(code.data(), code.size(), *p, hits, 2);
	CHECK(hits.size() == 1 && hits[0] == 20);

	std::memcpy(code.data() + 40, insn, sizeof(insn)); // second copy -> ambiguous
	hits.clear();
	pattern::find_all(code.data(), code.size(), *p, hits, 2);
	CHECK(hits.size() == 2);

	hits.clear();
	pattern::find_all(code.data(), 10, *p, hits, 2); // buffer shorter than pattern
	CHECK(hits.empty());
}

// -------------------------------------------------------------- settings xml

static void test_settings_xml(const std::string &data_dir)
{
	const std::string fixture = read_text(data_dir + "/system_v37.xml");
	CHECK(!fixture.empty());

	// Every built-in profile entry must exist exactly once in a real v37 file.
	std::vector<std::string> errors;
	auto profile = settings_xml::parse_profile(kDefaultProfileBody, errors);
	CHECK(errors.empty());
	CHECK(profile.size() >= 40);
	auto dlss = settings_xml::parse_profile(fixed_rules({}), errors);
	CHECK(errors.empty() && dlss.size() == 15);
	{
		// 1.4.1 defaults: TAA High, reflection MSAA off; the risky values only on request.
		auto value_of = [](const std::vector<settings_xml::ProfileEntry> &entries, const char *name) {
			for (const auto &entry : entries)
				if (entry.name == name)
					return entry.value;
			return std::string();
		};
		CHECK(value_of(dlss, "taa") == "kSettingLevel_High" && value_of(dlss, "reflectionMSAA") == "0");
		CHECK(value_of(profile, "waterReflectionQuality") == "kSettingLevel_High");
		CHECK(value_of(dlss, "waterRefractionQuality") == "kSettingLevel_High");
		CHECK(value_of(dlss, "windowed") == "0"); // exclusive fullscreen by default
		CHECK(value_of(dlss, "hdr") == "false");  // Psycho V by default: RenoDX makes the HDR
		std::vector<std::string> risky_errors;
		FixedRuleChoices risky_choices;
		risky_choices.taa_off = true;
		risky_choices.reflection_msaa_2x = true;
		risky_choices.exclusive_fullscreen = false;
		risky_choices.renodx_hdr = false;
		const auto risky = settings_xml::parse_profile(fixed_rules(risky_choices), risky_errors);
		CHECK(risky_errors.empty() && risky.size() == 14);
		CHECK(value_of(risky, "hdr") == "true"); // the game's own HDR
		CHECK(value_of(risky, "taa") == "kSettingLevel_Off" && value_of(risky, "reflectionMSAA") == "1");
		CHECK(value_of(risky, "windowed").empty()); // screen type left alone when the option is off
	}

	// The fixed rules win over an old/edited profile that still sets them
	// (e.g. RDR2MaxSettings.ini written by 1.2.0 with taa High, MSAA 8x).
	{
		std::vector<std::string> overridden;
		const auto merged = settings_xml::merge_fixed({ { "taa", "kSettingLevel_Off" }, { "ssao", "kSettingLevel_Ultra" }, { "reflectionMSAA", "3" }, { "waterRefractionQuality", "kSettingLevel_Ultra" } }, dlss, overridden);
		CHECK(overridden.size() == 3 && overridden[0] == "taa" && overridden[1] == "reflectionMSAA" && overridden[2] == "waterRefractionQuality");
		CHECK(merged.size() == 1 + dlss.size() && merged[0].name == "ssao");
		int taa_count = 0;
		for (const auto &entry : merged)
			taa_count += entry.name == "taa" && entry.value == "kSettingLevel_High";
		CHECK(taa_count == 1);
		std::string upgraded_xml = fixture;
		CHECK(settings_xml::apply(upgraded_xml, merged).problems.empty());
		CHECK(settings_xml::find(upgraded_xml, "waterRefractionQuality").element.value == "kSettingLevel_High");
		// Nothing in the built-in profile is also a fixed rule.
		std::vector<std::string> none;
		settings_xml::merge_fixed(profile, dlss, none);
		CHECK(none.empty());
	}

	// Optimized preset (1.5.18): every entry exists in a real v37 file, none is
	// a fixed rule, it only changes values the post covers, and the owner's
	// rules hold (no MSAA, no sharpening, reflection MSAA 2x via the choices).
	{
		std::vector<std::string> opt_errors;
		const auto optimized = settings_xml::parse_profile(kOptimizedProfileBody, opt_errors);
		CHECK(opt_errors.empty() && optimized.size() == 28);
		std::vector<std::string> none;
		settings_xml::merge_fixed(optimized, dlss, none);
		CHECK(none.empty());
		const auto laid = settings_xml::overlay(profile, optimized);
		CHECK(laid.size() == profile.size()); // every preset name is already in the max profile
		auto value_in = [](const std::vector<settings_xml::ProfileEntry> &entries, const char *name) {
			for (const auto &entry : entries)
				if (entry.name == name)
					return entry.value;
			return std::string();
		};
		CHECK(value_in(laid, "lightingQuality") == "kSettingLevel_High");
		CHECK(value_in(laid, "treeTessellationEnabled") == "true"); // owner keeps it on
		CHECK(value_in(laid, "lodScale") == "0.900000" && value_in(laid, "grassLod") == "2.000000");
		CHECK(value_in(laid, "waterSimulationQuality") == "3");
		CHECK(value_in(laid, "deepsurfaceQuality") == "kSettingLevel_Ultra"); // not in the post: max value kept
		CHECK(value_in(laid, "textureQuality") == "kSettingLevel_Ultra");
		// overlay appends names the base lacks, and replaces in place
		const auto small = settings_xml::overlay({ { "a", "1" }, { "b", "2" } }, { { "b", "3" }, { "c", "4" } });
		CHECK(small.size() == 3 && small[1].value == "3" && small[2].name == "c");
		std::string opt_xml = fixture;
		std::vector<std::string> ignored;
		FixedRuleChoices opt_choices;
		opt_choices.reflection_msaa_2x = true;
		const auto opt_fixed = settings_xml::parse_profile(fixed_rules(opt_choices), opt_errors);
		const auto opt_all = settings_xml::merge_fixed(laid, opt_fixed, ignored);
		const auto opt_result = settings_xml::apply(opt_xml, opt_all);
		for (const auto &problem : opt_result.problems)
			std::printf("  optimized problem: %s\n", problem.c_str());
		CHECK(opt_result.problems.empty());
		CHECK(settings_xml::find(opt_xml, "reflectionMSAA").element.value == "1");
		CHECK(settings_xml::find(opt_xml, "msaa").element.value == "0");
		CHECK(settings_xml::find(opt_xml, "sharpenIntensity").element.value == "0.000000");
		CHECK(settings_xml::find(opt_xml, "lodScale").element.value == "0.900000");
	}

	std::string xml = fixture;
	auto result = settings_xml::apply(xml, profile);
	for (const auto &problem : result.problems)
		std::printf("  profile problem: %s\n", problem.c_str());
	CHECK(result.problems.empty());
	CHECK(result.changed > 0);

	result = settings_xml::apply(xml, dlss);
	CHECK(result.problems.empty());

	// Values landed, shapes preserved.
	auto found = settings_xml::find(xml, "shadowQuality");
	CHECK(found.status == settings_xml::FindStatus::Found && found.element.form == settings_xml::Form::Text && found.element.value == "kSettingLevel_Ultra");
	found = settings_xml::find(xml, "anisotropicFiltering");
	CHECK(found.status == settings_xml::FindStatus::Found && found.element.form == settings_xml::Form::ValueAttr && found.element.value == "4");
	found = settings_xml::find(xml, "dlssIndex");
	CHECK(found.status == settings_xml::FindStatus::Found && found.element.value == "2");

	// The owner's rules with the 1.4.1 defaults: all sharpening off, TAA at
	// the game's High (DLSS replaces it), reflection MSAA off, in-game V-Sync
	// off (driver handles it), Reflex off.
	const auto value_of = [&](const char *name) { const auto f = settings_xml::find(xml, name); return f.status == settings_xml::FindStatus::Found ? f.element.value : std::string("<missing>"); };
	CHECK(value_of("taa") == "kSettingLevel_High");
	CHECK(value_of("sharpenIntensity") == "0.000000");
	CHECK(value_of("dlssSharpen") == "0.000000");
	CHECK(value_of("reflectionMSAA") == "0");
	CHECK(value_of("msaa") == "0");
	CHECK(value_of("fxaaEnabled") == "false");
	CHECK(value_of("vSync") == "0");
	CHECK(value_of("tripleBuffered") == "false");
	CHECK(value_of("ReflexSettings") == "kSettingReflex_Off");
	CHECK(value_of("windowed") == "0");
	CHECK(value_of("hdr") == "false");
	CHECK(value_of("hdr10PlusGaming") == "false" && value_of("hdrPeakBrightness") == "1000" && value_of("hdrFilmicMode") == "true"); // exact tag match
	CHECK(value_of("resolutionIndexWindowed") == "18"); // exact tag match: the windowed-mode resolution is untouched
	CHECK(xml.find("<anisotropicFiltering value=\"4\" />") != std::string::npos);

	// Each change is reported as "name: old -> new".
	{
		std::string fresh = fixture;
		const auto r = settings_xml::apply(fresh, { { "reflectionMSAA", "1" } });
		CHECK(r.changed == 1 && r.changed_entries.size() == 1 && r.changed_entries[0] == "reflectionMSAA: 0 -> 1");
	}

	// Idempotent: a second pass changes nothing.
	const std::string once = xml;
	result = settings_xml::apply(xml, profile);
	CHECK(result.changed == 0 && xml == once);

	// Only values changed: removing every value from both documents leaves them identical.
	auto strip_values = [&](std::string text) {
		for (const auto &entry : profile)
		{
			const auto f = settings_xml::find(text, entry.name);
			if (f.status == settings_xml::FindStatus::Found)
				text.erase(f.element.value_pos, f.element.value_len);
		}
		for (const auto &entry : dlss)
		{
			const auto f = settings_xml::find(text, entry.name);
			if (f.status == settings_xml::FindStatus::Found)
				text.erase(f.element.value_pos, f.element.value_len);
		}
		return text;
	};
	CHECK(strip_values(fixture) == strip_values(xml));

	// Settings the profile does not mention are untouched (preferences, resolution).
	for (const char *untouched : { "screenWidth", "hdrPeakBrightness", "motionBlur", "scalingMode", "msaa", "videoCardDescription" })
		CHECK(settings_xml::find(fixture, untouched).element.value == settings_xml::find(xml, untouched).element.value);

	// API switch round trip; the rest of the file stays as it was.
	std::string api_xml = xml;
	CHECK(settings_xml::apply(api_xml, { { "API", std::string(settings_xml::kApiDx12) } }).changed == 1);
	CHECK(settings_xml::find(api_xml, "API").element.value == settings_xml::kApiDx12);
	CHECK(settings_xml::apply(api_xml, { { "API", std::string(settings_xml::kApiVulkan) } }).changed == 1);
	CHECK(api_xml == xml);

	// Tag matching is exact ("taa" must not match "ssdoTAABlendEnabled" etc.).
	found = settings_xml::find(xml, "taa");
	CHECK(found.status == settings_xml::FindStatus::Found && found.element.value == "kSettingLevel_High");
	CHECK(settings_xml::find(xml, "hdr").element.value == "false"); // not hdr10PlusGaming/hdrIntensity/...

	// A launcher update can replace the format or leave a partial document.
	CHECK(settings_xml::supported_revision(fixture) == 37);
	const std::string begin = "<rage__fwuiSystemSettingsCollection>";
	const std::string end = "</rage__fwuiSystemSettingsCollection>";
	CHECK(settings_xml::supported_revision(begin + "<version value=\"38\" />" + end) == 0);
	CHECK(settings_xml::supported_revision(begin + "<version value=\"37\" />") == 0);
	CHECK(settings_xml::supported_revision(begin + "<version>37</version>" + end) == 0);
	CHECK(settings_xml::supported_revision(begin + "<version value=\"37\" />" + end + "<extra/>") == 0);
	CHECK(settings_xml::supported_revision(begin + "<version value=\"37\" /><version value=\"37\" />" + end) == 0);
	CHECK(settings_xml::supported_revision(begin + "<version value=\"37x\" />" + end) == 0);

	// Missing, ambiguous, malformed and unsafe input.
	CHECK(settings_xml::find(xml, "doesNotExist").status == settings_xml::FindStatus::Missing);
	CHECK(settings_xml::find("<a>1</a><a>2</a>", "a").status == settings_xml::FindStatus::Ambiguous);
	CHECK(settings_xml::find("<a><b/></a>", "a").status == settings_xml::FindStatus::Malformed);
	CHECK(settings_xml::find("<a/>", "a").status == settings_xml::FindStatus::Malformed);
	CHECK(!settings_xml::is_safe_value("x\" /><evil"));
	CHECK(!settings_xml::is_safe_value(""));

	errors.clear();
	auto parsed = settings_xml::parse_profile("; comment\r\n[section]\r\na = 1\r\nbad line\r\nb = <x>\r\nAPI = kSettingAPI_DX12\r\na = 2 # trailing\r\n", errors);
	CHECK(parsed.size() == 1 && parsed[0].name == "a" && parsed[0].value == "2");
	CHECK(errors.size() == 3);

	std::string tiny = "<r><a>1</a></r>";
	result = settings_xml::apply(tiny, { { "a", "2" }, { "zz", "1" } });
	CHECK(tiny == "<r><a>2</a></r>" && result.changed == 1 && result.problems.size() == 1);

	// Capture reads the current values back for the same names.
	std::vector<std::string> problems;
	auto captured = settings_xml::capture(fixture, profile, problems);
	CHECK(problems.empty() && captured.size() == profile.size());
	CHECK(settings_xml::find(fixture, captured[0].name).element.value == captured[0].value);

	// Serialised profile parses back to the same entries.
	errors.clear();
	auto reparsed = settings_xml::parse_profile(settings_xml::serialize_profile(captured, kDefaultProfileHeader), errors);
	CHECK(errors.empty() && reparsed.size() == captured.size());
	for (size_t i = 0; i < reparsed.size() && i < captured.size(); ++i)
		CHECK(reparsed[i].name == captured[i].name && reparsed[i].value == captured[i].value);

	// Same file with LF line endings behaves the same.
	std::string lf = fixture;
	for (size_t pos; (pos = lf.find("\r\n")) != std::string::npos;)
		lf.erase(pos, 1);
	result = settings_xml::apply(lf, profile);
	CHECK(result.problems.empty());
}

// ---------------------------------------------------------------- ngx params

namespace fake_ngx
{
	// Mimics the driver's parameter block: an object whose first member is a
	// vtable pointer, with Get(const char*, unsigned int*) in slot 12.
	struct Object
	{
		void **vtable;
		std::map<std::string, unsigned int> values;
	};

	int32_t get_ui(void *self, const char *name, unsigned int *out)
	{
		auto &values = static_cast<Object *>(self)->values;
		const auto it = values.find(name);
		if (it == values.end())
			return static_cast<int32_t>(0xBAD00000u | 16); // UnsupportedParameter
		*out = it->second;
		return 1;
	}

	void set_ui(void *self, const char *name, unsigned int value)
	{
		static_cast<Object *>(self)->values[name] = value;
	}

	void *g_vtable[ngx::kVtableSlotCount] = {};

	bool plain_write(void **slot, void *value)
	{
		*slot = value;
		return true;
	}

	unsigned int call_get_ui(Object &object, const char *name, int32_t *result_out = nullptr)
	{
		unsigned int value = 0;
		const auto fn = reinterpret_cast<ngx::GetUIFn>(object.vtable[ngx::kSlotGetUI]);
		const int32_t result = fn(&object, name, &value);
		if (result_out)
			*result_out = result;
		return value;
	}
}

static void test_ngx_params()
{
	using namespace fake_ngx;
	for (auto &slot : g_vtable)
		slot = reinterpret_cast<void *>(&plain_write); // any non-null filler
	g_vtable[ngx::kSlotGetUI] = reinterpret_cast<void *>(&get_ui);

	Object block { g_vtable, { { "Width", 3440 }, { "Height", 1440 }, { "OutWidth", 2293 }, { "OutHeight", 960 },
		{ "DLSS.Get.Dynamic.Max.Render.Width", 3440 }, { "DLSS.Get.Dynamic.Min.Render.Height", 480 } } };

	CHECK(ngx::hook_parameter_object(nullptr, &plain_write) == ngx::HookResult::Invalid);
	CHECK(ngx::hook_parameter_object(&block, &plain_write) == ngx::HookResult::Installed);
	CHECK(g_vtable[ngx::kSlotGetUI] == reinterpret_cast<void *>(&ngx::hooked_get_ui));
	CHECK(ngx::hook_parameter_object(&block, &plain_write) == ngx::HookResult::AlreadyInstalled);

	// Off: values pass through unchanged.
	ngx::set_force_dlaa(false);
	CHECK(call_get_ui(block, "OutWidth") == 2293);
	CHECK(call_get_ui(block, "OutHeight") == 960);
	CHECK(call_get_ui(block, "Width") == 3440);

	// On: render size becomes the output size (DLAA).
	ngx::set_force_dlaa(true);
	CHECK(call_get_ui(block, "OutWidth") == 3440);
	CHECK(call_get_ui(block, "OutHeight") == 1440);
	CHECK(call_get_ui(block, "DLSS.Get.Dynamic.Min.Render.Height") == 1440);
	CHECK(call_get_ui(block, "DLSS.Get.Dynamic.Max.Render.Width") == 3440);
	CHECK(call_get_ui(block, "Width") == 3440); // other names untouched
	// Names that share the quick prefix check but are not render sizes.
	block.values["O"] = 7;
	block.values["Out"] = 7;
	block.values["OutWidthX"] = 7;
	block.values["DLSS.Get.Dynamic.Max.Render.Depth"] = 7;
	block.values["DLSS"] = 7;
	CHECK(call_get_ui(block, "O") == 7);
	CHECK(call_get_ui(block, "Out") == 7);
	CHECK(call_get_ui(block, "OutWidthX") == 7);
	CHECK(call_get_ui(block, "DLSS.Get.Dynamic.Max.Render.Depth") == 7);
	CHECK(call_get_ui(block, "DLSS") == 7);
	for (const char *name : { "O", "Out", "OutWidthX", "DLSS.Get.Dynamic.Max.Render.Depth", "DLSS" })
		block.values.erase(name);

	int32_t result = 0;
	call_get_ui(block, "NotThere", &result);
	CHECK(!ngx::succeeded(result)); // failures pass through

	// A render size above the output means a misread block: leave it alone.
	block.values["OutWidth"] = 5000;
	CHECK(call_get_ui(block, "OutWidth") == 5000);
	block.values["OutWidth"] = 0; // "not set" is not overridden either
	CHECK(call_get_ui(block, "OutWidth") == 0);
	block.values["OutWidth"] = 2293;
	block.values.erase("Width"); // output unknown: pass through
	CHECK(call_get_ui(block, "OutWidth") == 2293);

	const ngx::Stats stats = ngx::stats();
	CHECK(stats.hooked_vtables == 1);
	CHECK(stats.last_output_height == 1440 && stats.last_render_height == 960);
	CHECK(stats.overrides == 3); // OutWidth, OutHeight, Min.Render.Height (Max.Render.Width was already native)

	// Preset K: written for every quality mode and read back through the
	// (hooked) Get, which passes these names through unchanged.
	CHECK(ngx::preset_from_letter("K") == ngx::kPresetK);
	CHECK(ngx::preset_from_letter("k") == 11);
	CHECK(ngx::preset_from_letter("J") == 10);
	CHECK(ngx::preset_from_letter("A") == 1);
	CHECK(ngx::preset_from_letter("G") == ngx::kPresetInvalid); // reserved
	CHECK(ngx::preset_from_letter("KK") == ngx::kPresetInvalid);
	CHECK(ngx::preset_from_letter("") == ngx::kPresetInvalid);
	CHECK(ngx::preset_letter(11) == 'K' && ngx::preset_letter(0) == '-');

	g_vtable[ngx::kSlotSetUI] = reinterpret_cast<void *>(&set_ui);
	CHECK(ngx::apply_preset(&block, ngx::kPresetDefault) == 0); // "game's choice": nothing written
	CHECK(block.values.count("DLSS.Hint.Render.Preset.Quality") == 0);
	block.values["DLSS.Hint.Render.Preset.Quality"] = 6; // the game's own hint gets replaced
	CHECK(ngx::apply_preset(&block, ngx::kPresetK) == 6);
	CHECK(block.values["DLSS.Hint.Render.Preset.DLAA"] == 11);
	CHECK(block.values["DLSS.Hint.Render.Preset.Quality"] == 11);
	CHECK(block.values["DLSS.Hint.Render.Preset.UltraPerformance"] == 11);
	CHECK(ngx::stats().preset_applications == 1 && ngx::stats().last_preset_verified == 6);
	CHECK(ngx::apply_preset(nullptr, ngx::kPresetK) == 0);
}

// ------------------------------------------------------------------ pe exports

static std::vector<uint8_t> map_image(const std::string &file_path)
{
	// Lays the file out the way the Windows loader would (sections at their RVAs).
	const std::string file = read_text(file_path);
	if (file.size() < 0x400)
		return {};
	const auto *raw = reinterpret_cast<const uint8_t *>(file.data());
	uint32_t lfanew, size_of_image, size_of_headers;
	std::memcpy(&lfanew, raw + 0x3C, 4);
	uint16_t section_count, optional_size;
	std::memcpy(&section_count, raw + lfanew + 6, 2);
	std::memcpy(&optional_size, raw + lfanew + 20, 2);
	const uint8_t *opt = raw + lfanew + 24;
	std::memcpy(&size_of_image, opt + 56, 4);
	std::memcpy(&size_of_headers, opt + 60, 4);

	std::vector<uint8_t> image(size_of_image, 0);
	std::memcpy(image.data(), raw, size_of_headers);
	const uint8_t *sections = opt + optional_size;
	for (uint16_t i = 0; i < section_count; ++i)
	{
		const uint8_t *s = sections + i * 40;
		uint32_t virtual_size, rva, raw_size, raw_offset;
		std::memcpy(&virtual_size, s + 8, 4);
		std::memcpy(&rva, s + 12, 4);
		std::memcpy(&raw_size, s + 16, 4);
		std::memcpy(&raw_offset, s + 20, 4);
		const uint32_t copy = raw_size < virtual_size || virtual_size == 0 ? raw_size : virtual_size;
		if (rva + copy <= image.size() && raw_offset + copy <= file.size())
			std::memcpy(image.data() + rva, raw + raw_offset, copy);
	}
	return image;
}

static void test_pe_exports(const std::string &dll_path, const std::string &expected_rva_hex)
{
	if (dll_path.empty())
	{
		std::printf("  (pe export test skipped: no DLL given)\n");
		return;
	}
	std::vector<uint8_t> image = map_image(dll_path);
	CHECK(!image.empty());
	CHECK(pe::image_size(image.data()) == image.size());

	auto slot = pe::find_export(image.data(), "NVSDK_NGX_VULKAN_GetCapabilityParameters");
	CHECK(slot.has_value() && !slot->is_forwarder);
	if (slot && !expected_rva_hex.empty())
		CHECK(slot->rva == std::stoul(expected_rva_hex, nullptr, 16)); // matches objdump
	CHECK(pe::find_export(image.data(), "NVSDK_NGX_D3D12_AllocateParameters").has_value());
	CHECK(!pe::find_export(image.data(), "NVSDK_NGX_D3D11_GetParameters").has_value());
	CHECK(!pe::find_export(image.data(), "NVSDK_NGX_VULKAN_GetCapabilityParameter").has_value()); // prefix only

	// Redirecting: write a new RVA and read it back through the table.
	if (slot)
	{
		*slot->function_rva = 0x12345;
		auto again = pe::find_export(image.data(), "NVSDK_NGX_VULKAN_GetCapabilityParameters");
		CHECK(again && again->rva == 0x12345);
	}

	// Import table: the IAT entry for user32!GetAsyncKeyState. Before the
	// loader binds it, the entry holds the RVA of its hint/name record.
	uint64_t *import_slot = pe::find_import(image.data(), "USER32.dll", "GetAsyncKeyState");
	CHECK(import_slot != nullptr);
	if (import_slot)
	{
		const size_t offset = reinterpret_cast<uint8_t *>(import_slot) - image.data();
		CHECK(offset + 8 <= image.size());
		const uint64_t hint_name_rva = *import_slot;
		CHECK(hint_name_rva + 2 + 17 <= image.size());
		if (hint_name_rva + 2 + 17 <= image.size())
			CHECK(std::strcmp(reinterpret_cast<const char *>(image.data() + hint_name_rva + 2), "GetAsyncKeyState") == 0);
		// Redirecting it is a plain pointer write the reader then finds again.
		*import_slot = 0x1122334455667788ull;
		CHECK(pe::find_import(image.data(), "user32.dll", "GetAsyncKeyState") == import_slot); // DLL name case-insensitive
	}
	CHECK(pe::find_import(image.data(), "user32.dll", "GetKeyState") == nullptr);      // not imported
	CHECK(pe::find_import(image.data(), "kernel32.dll", "GetAsyncKeyState") == nullptr); // wrong DLL
	CHECK(pe::find_import(image.data(), "user32.dll", "GetAsyncKeyStat") == nullptr);  // prefix only

	CHECK(pe::image_size(nullptr) == 0);
	std::vector<uint8_t> junk(4096, 0);
	CHECK(pe::image_size(junk.data()) == 0);
	CHECK(!pe::find_export(junk.data(), "x").has_value());
	CHECK(pe::find_import(junk.data(), "user32.dll", "x") == nullptr);
}

// ------------------------------------------------------------------ status report

static void test_status_report()
{
	const uint64_t before = status_revision();
	set_status(Feature::BlackBars, State::Ok, "patched 2 of 2");
	set_status(Feature::Dlaa, State::Error, "could not hook");
	CHECK(status_revision() > before);

	const uint64_t same = status_revision();
	set_status(Feature::BlackBars, State::Ok, "patched 2 of 2"); // unchanged: no new revision
	CHECK(status_revision() == same);

	const std::string report = build_report("HEADER");
	CHECK(report.rfind("HEADER\n", 0) == 0);
	CHECK(report.find("Black bars: Active - patched 2 of 2\n") != std::string::npos);
	CHECK(report.find("DLAA / DLSS Quality: Failed - could not hook\n") != std::string::npos);
	CHECK(report.find("NVIDIA profile: Off\n") != std::string::npos);
	CHECK(report.find("RTSS FPS cap: Off\n") != std::string::npos);
	CHECK(report.find("Purge protection: Off\n") != std::string::npos);
	CHECK(report.find("Graphics API: Off\n") != std::string::npos);
	CHECK(report.find("ERROR DLAA / DLSS Quality: could not hook\n") != std::string::npos); // status changes are logged

	for (size_t i = 0; i < kMaxReportLogLines + 50; ++i)
		log(LogLevel::Info, "line " + std::to_string(i));
	const std::string trimmed = build_report("");
	CHECK(trimmed.find("INFO  line 49\n") == std::string::npos);
	CHECK(trimmed.find("INFO  line 50\n") != std::string::npos);
	CHECK(trimmed.find("INFO  line " + std::to_string(kMaxReportLogLines + 49) + "\n") != std::string::npos);
}

// ------------------------------------------------------------------ RTSS profile

static void test_rtss_cfg()
{
	// Shape of an RTSS profile (CRLF, sections, keys with similar prefixes).
	const std::string original =
		"[OSD]\r\nEnableOSD=1\r\n\r\n[Framerate]\r\nLimit=0\r\nLimitDenominator=1\r\nLimitTime=0\r\n\r\n[Hooking]\r\nEnableHooking=1\r\n";
	CHECK(rtss::get_value(original, "Limit") == std::optional<std::string>("0"));
	CHECK(rtss::get_value(original, "limitdenominator") == std::optional<std::string>("1"));
	CHECK(!rtss::get_value(original, "PassiveWait"));
	CHECK(!rtss::get_value(original, "Limi"));

	std::string text = original;
	CHECK(rtss::set_value(text, "Framerate", "Limit", "120"));
	CHECK(rtss::get_value(text, "Limit") == std::optional<std::string>("120"));
	CHECK(rtss::get_value(text, "LimitTime") == std::optional<std::string>("0")); // similar key untouched
	CHECK(!rtss::set_value(text, "Framerate", "Limit", "120"));                   // already set: no change
	CHECK(!rtss::set_value(text, "Framerate", "LimitDenominator", "1"));

	// Missing key: added inside [Framerate], before [Hooking], with CRLF.
	CHECK(rtss::set_value(text, "Framerate", "PassiveWait", "1"));
	CHECK(text.find("LimitTime=0\r\nPassiveWait=1\r\n\r\n[Hooking]") != std::string::npos);
	CHECK(rtss::get_value(text, "EnableHooking") == std::optional<std::string>("1"));

	// Missing section: appended at the end.
	std::string bare = "[OSD]\nEnableOSD=1";
	CHECK(rtss::set_value(bare, "Framerate", "Limit", "120"));
	CHECK(bare == "[OSD]\nEnableOSD=1\n\n[Framerate]\nLimit=120\n");

	// Section is the last one and has no final line break.
	std::string last = "[Framerate]\nLimit=0";
	CHECK(rtss::set_value(last, "Framerate", "PassiveWait", "1"));
	CHECK(last == "[Framerate]\nLimit=0\nPassiveWait=1\n");

	// Spaces around the value are ignored when comparing.
	std::string spaced = "[Framerate]\nLimit = 120 \n";
	CHECK(rtss::get_value(spaced, "Limit") == std::optional<std::string>("120"));
	CHECK(!rtss::set_value(spaced, "Framerate", "Limit", "120"));

	std::string empty;
	CHECK(rtss::set_value(empty, "Framerate", "Limit", "120"));
	CHECK(empty == "[Framerate]\nLimit=120\n");

	// The wanted values the add-on enforces (owner's rule: 120 FPS, passive waiting).
	CHECK(std::string(rtss::kWanted[0].key) == "Limit" && std::string(rtss::kWanted[0].value) == "120");
	CHECK(std::string(rtss::kWanted[1].key) == "LimitDenominator" && std::string(rtss::kWanted[1].value) == "1");
	CHECK(std::string(rtss::kWanted[2].key) == "PassiveWait" && rtss::kWanted[2].needs_key_in_global);
}

// An RDR2-shaped save: big-endian 4, UTF-16LE title, zero, then `body`.
static std::string fake_save(const std::string &title, const std::string &body)
{
	std::string bytes("\0\0\0\x04", 4);
	for (const char c : title)
	{
		bytes.push_back(c);
		bytes.push_back('\0');
	}
	bytes.append("\0\0", 2);
	return bytes + body;
}

static void test_save_library()
{
	namespace fs = std::filesystem;
	using namespace rdr2max::save_library;
	const fs::path root = fs::temp_directory_path() / "rdr2max-test-library";
	std::error_code ec;
	fs::remove_all(root, ec);

	// Header validation and titles.
	CHECK(save_title(fake_save("(Autosave) Fundraiser (29.3%)", "x")) == std::optional<std::string>("(Autosave) Fundraiser (29.3%)"));
	CHECK(!save_title(std::string("\0\0\0\x05" "A\0\0\0", 8)));        // wrong version word
	CHECK(!save_title(std::string("\0\0\0\x04" "\0\0", 6)));          // empty title
	CHECK(!save_title(std::string("\0\0\0\x04" "A\0B\0", 8)));        // no terminator
	CHECK(!save_title(std::string("\0\0\0\x04" "\x01\0\0\0", 8)));    // control character
	CHECK(!save_title("not a save at all"));

	// A small valid thumbnail to store with an entry.
	Thumbnail small;
	small.width = 4;
	small.height = 2;
	small.rgba.assign(4 * 2 * 4, 255);

	// Add, list (newest first), verify, thumbnails.
	CHECK(list(root, Kind::Quick).empty());
	const std::string save1 = fake_save("First (01.0%)", std::string(1000, 'a'));
	const std::string save2 = fake_save("Second (2.0%)", std::string(1000, 'b'));
	auto added1 = add(root, Kind::Quick, save1, &small, 1000);
	auto added2 = add(root, Kind::Quick, save2, nullptr, 2000);
	CHECK(added1.entry && added2.entry && added1.entry->id == 1 && added2.entry->id == 2);
	CHECK(!add(root, Kind::Quick, "garbage", nullptr, 3000).entry);
	auto quick = list(root, Kind::Quick);
	CHECK(quick.size() == 2 && quick[0].id == 2 && quick[0].title == "Second (2.0%)" && quick[1].has_thumbnail && !quick[0].has_thumbnail);
	CHECK(list(root, Kind::Auto).empty()); // lists are independent

	// Regression (1.5.11): the game wrote an Auto Save 73 s after reporting it
	// done; the wait for the file must outlast that comfortably.
	CHECK(save_slots::kSaveFileWait >= std::chrono::seconds(150));
	{
		const auto started = fs::file_time_type::clock::now();
		const save_slots::SlotStamp before { 15, started - std::chrono::minutes(5), 751024 };
		const save_slots::SlotStamp late { 15, started + std::chrono::seconds(73), 751024 }; // same slot and size, written later
		CHECK(save_slots::is_new_save(before, late, started));
		CHECK(!save_slots::is_new_save(before, before, started));
	}

	// Regression (1.5.11): the game titles every save made through its save
	// function "(Autosave) ...", Quick Saves included. The library never shows
	// that prefix, and the list an entry is in alone says Quick or Auto.
	CHECK(library_title("(Autosave) Money Lending and Other Sins - IV (33.1%)") == "Money Lending and Other Sins - IV (33.1%)");
	CHECK(library_title("(AUTOSAVE)  Fundraiser (29.3%)") == "Fundraiser (29.3%)");
	CHECK(library_title("Fundraiser (29.3%)") == "Fundraiser (29.3%)");
	CHECK(library_title("(Autosave)") == "(Autosave)");   // nothing after it: keep the game's title
	CHECK(library_title("(Autosave)   ") == "(Autosave)   ");
	CHECK(library_title("") == "");
	CHECK(library_title("Autosave X") == "Autosave X");
	{
		const fs::path titles_root = root / "titles";
		const std::string game_autosave_title = fake_save("(Autosave) Money Lending (33.1%)", std::string(1000, 'q'));
		auto quick_added = add(titles_root, Kind::Quick, game_autosave_title, nullptr, 1000);
		auto auto_added = add(titles_root, Kind::Auto, game_autosave_title, nullptr, 1000);
		CHECK(quick_added.entry && quick_added.entry->title == "Money Lending (33.1%)" && quick_added.entry->kind == Kind::Quick);
		CHECK(auto_added.entry && auto_added.entry->title == "Money Lending (33.1%)" && auto_added.entry->kind == Kind::Auto);
		const auto quick_listed = list(titles_root, Kind::Quick);
		CHECK(quick_listed.size() == 1 && quick_listed[0].title == "Money Lending (33.1%)" && quick_listed[0].kind == Kind::Quick);
		CHECK(list(titles_root, Kind::Auto).size() == 1);
		std::string title_error;
		CHECK(read_verified(quick_listed[0], title_error) == std::optional<std::string>(game_autosave_title)); // the save itself is untouched
	}
	std::string error;
	CHECK(read_verified(quick[1], error) == std::optional<std::string>(save1));
	const auto thumb = read_thumbnail(quick[1]);
	CHECK(thumb && thumb->width == 4 && thumb->rgba == small.rgba);

	// Damage is detected, never silently used.
	portable_file::write(quick[0].save_path(), save1.substr(0, 10));
	quick = list(root, Kind::Quick);
	CHECK(!quick[0].readable && !read_verified(quick[0], error) && !error.empty());
	portable_file::write(quick[0].save_path(), save1); // same size as save2, different bytes
	quick = list(root, Kind::Quick);
	CHECK(quick[0].readable && !read_verified(quick[0], error));

	// Retention removes the oldest; ids keep counting up.
	for (int i = 0; i < 5; ++i)
		add(root, Kind::Quick, save2, nullptr, 3000 + i);
	CHECK(list(root, Kind::Quick).size() == 7 && excess(root, Kind::Quick, 3) == 4);
	std::vector<std::string> errors;
	CHECK(enforce_keep(root, Kind::Quick, 3, errors) == 4 && errors.empty());
	quick = list(root, Kind::Quick);
	CHECK(quick.size() == 3 && quick[0].id == 7 && quick[2].id == 5);
	CHECK(add(root, Kind::Quick, save2, nullptr, 9000).entry->id == 8);

	// Interrupted adds are cleaned up and never listed.
	fs::create_directories(root / "quick" / ".staging-00000099");
	CHECK(list(root, Kind::Quick).size() == 4);
	clean_staging(root);
	CHECK(!fs::exists(root / "quick" / ".staging-00000099"));

	// remove() only deletes numbered entry folders.
	Entry foreign;
	foreign.folder = root / "quick";
	CHECK(!remove(foreign, error) && fs::exists(root / "quick"));
	fs::remove_all(root, ec);
}

static void test_thumbnail()
{
	using thumbnail::PixelFormat;
	using thumbnail::make;

	// SDR: fits inside the box keeping the aspect ratio, never upscales,
	// averages in linear light (black/white columns -> 50% linear = sRGB 188).
	std::vector<uint8_t> rgba(8 * 4 * 4, 0);
	for (size_t i = 0; i < rgba.size(); i += 4)
	{
		const uint8_t v = (i / 4) % 2 ? 255 : 0; // alternating columns
		rgba[i] = rgba[i + 1] = rgba[i + 2] = v;
	}
	const auto small = make(rgba.data(), 8, 4, PixelFormat::Rgba8, 4, 4);
	CHECK(small.valid() && small.width == 4 && small.height == 2);
	CHECK(small.rgba[0] == 188 && small.rgba[1] == 188 && small.rgba[3] == 255);
	CHECK(make(rgba.data(), 8, 4, PixelFormat::Rgba8, 100, 100).width == 8);
	CHECK(!make(nullptr, 8, 4, PixelFormat::Rgba8).valid());
	CHECK(!make(rgba.data(), 0, 4, PixelFormat::Rgba8).valid());

	// Channel order: BGRA puts byte 2 in red.
	const uint8_t bgra[4] = { 10, 20, 200, 0 };
	const auto one = make(bgra, 1, 1, PixelFormat::Bgra8);
	CHECK(one.valid() && one.rgba[0] == 200 && one.rgba[1] == 20 && one.rgba[2] == 10 && one.rgba[3] == 255);

	// A 4K capture becomes at most 320x180.
	std::vector<uint8_t> big(size_t(3840) * 2160 * 4, 128);
	const auto fitted = make(big.data(), 3840, 2160, PixelFormat::Bgra8);
	CHECK(fitted.width == 320 && fitted.height == 180 && fitted.rgba[0] == 128);

	// HDR10: PQ code for 203 nits (paper white, ~0.58) is about SDR white
	// after tone mapping, so it should come out bright but not clipped;
	// black stays black; red/blue order follows the format.
	auto pq_code = [](double nits) {
		const double m1 = 2610.0 / 16384, m2 = 2523.0 / 4096 * 128, c1 = 3424.0 / 4096, c2 = 2413.0 / 4096 * 32, c3 = 2392.0 / 4096 * 32;
		const double y = std::pow(nits / 10000.0, m1);
		return static_cast<uint32_t>(std::lround(std::pow((c1 + c2 * y) / (1 + c3 * y), m2) * 1023));
	};
	auto pack = [](uint32_t lo, uint32_t mid, uint32_t hi) {
		const uint32_t v = lo | mid << 10 | hi << 20 | 3u << 30;
		return std::vector<uint8_t> { uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24) };
	};
	const uint32_t white = pq_code(203);
	const auto grey = make(pack(white, white, white).data(), 1, 1, PixelFormat::Rgb10a2);
	CHECK(grey.valid() && grey.rgba[0] > 150 && grey.rgba[0] < 255 && grey.rgba[0] == grey.rgba[1] && grey.rgba[1] == grey.rgba[2]);
	const auto black = make(pack(0, 0, 0).data(), 1, 1, PixelFormat::Rgb10a2);
	CHECK(black.rgba[0] == 0 && black.rgba[1] == 0 && black.rgba[2] == 0 && black.rgba[3] == 255);
	const auto red = make(pack(white, 0, 0).data(), 1, 1, PixelFormat::Rgb10a2);
	CHECK(red.rgba[0] > 100 && red.rgba[2] == 0);
	const auto blue = make(pack(white, 0, 0).data(), 1, 1, PixelFormat::Bgr10a2); // low bits are blue here
	CHECK(blue.rgba[2] > 100 && blue.rgba[0] == 0);
	// Highlights roll off instead of every bright value clipping to 255.
	const auto bright = make(pack(pq_code(1000), pq_code(1000), pq_code(1000)).data(), 1, 1, PixelFormat::Rgb10a2);
	CHECK(bright.rgba[0] > grey.rgba[0]);

	// scRGB FP16: 1.0 (80 nits) is dimmer than paper white, 0 is black.
	const uint16_t half_one = 0x3C00, half_zero = 0;
	const uint16_t fp16[8] = { half_one, half_one, half_one, half_one, half_zero, half_zero, half_zero, half_one };
	const auto scrgb = make(reinterpret_cast<const uint8_t *>(fp16), 2, 1, PixelFormat::Rgba16f);
	CHECK(scrgb.width == 2 && scrgb.rgba[0] > 60 && scrgb.rgba[0] < grey.rgba[0] && scrgb.rgba[4] == 0);
}

static void test_ccd_pick()
{
	using namespace ccd_pick;
	constexpr uint64_t MB = 1024 * 1024;
	NoLock why = NoLock::None;
	// 9950X3D: CCD0 96 MB (threads 0-15), CCD1 32 MB (16-31), listed twice.
	const std::vector<L3> x3d = { { 96 * MB, 0, 0x0000FFFFull }, { 32 * MB, 0, 0xFFFF0000ull }, { 96 * MB, 0, 0x0000FFFFull } };
	const auto choice = pick(x3d, &why);
	CHECK(choice && choice->mask == 0x0000FFFFull && choice->size_bytes == 96 * MB && why == NoLock::None);
	CHECK(count_bits(choice ? choice->mask : 0) == 16);
	// V-Cache on the second CCD.
	const auto second = pick({ { 32 * MB, 0, 0xFFull }, { 96 * MB, 0, 0xFF00ull } });
	CHECK(second && second->mask == 0xFF00ull);
	// 9800X3D / 7800X3D: one L3.
	CHECK(!pick({ { 96 * MB, 0, 0xFFFFull } }, &why) && why == NoLock::SingleCache);
	// 9950X: two equal CCDs.
	CHECK(!pick({ { 32 * MB, 0, 0xFFFFull }, { 32 * MB, 0, 0xFFFF0000ull } }, &why) && why == NoLock::SameSize);
	// Bigger cache in another processor group.
	CHECK(!pick({ { 32 * MB, 0, 0xFFull }, { 96 * MB, 1, 0xFFull } }, &why) && why == NoLock::OtherGroup);
	CHECK(!pick({}, &why) && why == NoLock::SingleCache);
}

static void test_hdr_mode()
{
	using namespace hdr_mode;
	// ReShade's '\0'-separated lists.
	CHECK(split_list(std::string("A\0B", 3)) == (std::vector<std::string> { "A", "B" }));
	CHECK(split_list("").empty());
	// UI brightness as RenoDX will use it.
	CHECK(ui_nits_in_effect(false, 0.0f) == kUiNitsDefault);
	CHECK(ui_nits_in_effect(true, 250.0f) == 250.0f);
	CHECK(ui_nits_in_effect(true, 10.0f) == kUiNitsMin);
	CHECK(ui_nits_in_effect(true, 9000.0f) == kUiNitsMax);
	CHECK(ui_nits_in_effect(true, std::numeric_limits<float>::quiet_NaN()) == kUiNitsDefault);
	// Peak brightness from the screen's report.
	CHECK(peak_for_screen(1015.27f) == std::optional<float>(1015.0f));
	CHECK(peak_for_screen(465.0f) == std::optional<float>(465.0f));
	CHECK(!peak_for_screen(0.0f) && !peak_for_screen(50.0f) && !peak_for_screen(20000.0f));
	CHECK(!peak_for_screen(std::numeric_limits<float>::quiet_NaN()));
	CHECK(peak_nits_in_effect(false, 0.0f) == kPeakNitsDefault);
	CHECK(peak_nits_in_effect(true, 20000.0f) == kPeakNitsMax);
	// RenoDX's running ShaderInjectData, found by value.
	{
		std::vector<float> memory(200, 0.0f);
		const float injection[kInjectionFloats] = { 2, 800, 203, 203, 0, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0.37f, 0, 0, 0, 1 };
		std::copy(std::begin(injection), std::end(injection), memory.begin() + 37);
		const InjectionExpect expect { 2.0f, 203.0f, 203.0f };
		CHECK(find_injection(memory.data(), memory.size(), expect) == (std::vector<size_t> { 37 }));
		CHECK(injection_plausible(memory.data() + 37));
		CHECK(find_injection(memory.data(), memory.size(), { 2.0f, 203.0f, 150.0f }).empty()); // other saved value
		// Two copies: ambiguous, the caller must not use either.
		std::copy(std::begin(injection), std::end(injection), memory.begin() + 120);
		CHECK(find_injection(memory.data(), memory.size(), expect).size() == 2);
		// Not a struct: a NaN, an impossible tone mapper or is_tonemapped.
		memory[120 + 9] = std::numeric_limits<float>::quiet_NaN();
		memory[37 + kInjectionIsTonemapped] = 0.5f;
		CHECK(find_injection(memory.data(), memory.size(), expect).empty());
		// Too short to hold the struct.
		CHECK(find_injection(memory.data(), kInjectionFloats - 1, expect).empty());
	}
	CHECK(join_list({ "A", "B" }) == std::string("A\0B", 3));
	CHECK(split_list(join_list({ "Generic Depth", "RenoDX@renodx-rdr2vk.addon64" })).size() == 2);

	// Psycho V: RenoDX enabled (any form), the recommended built-ins off, others kept.
	std::vector<std::string> changes;
	auto list = disabled_addons({ "Other", "RenoDX", "RenoDX@renodx-rdr2vk.addon64" }, true, changes);
	CHECK(list == (std::vector<std::string> { "Other", "Generic Depth", "Effect Runtime Sync" }));
	CHECK(changes.size() == 4);
	changes.clear();
	CHECK(disabled_addons(list, true, changes) == list && changes.empty()); // already right: no change

	// Game's own HDR: RenoDX disabled once; the rest untouched.
	list = disabled_addons(list, false, changes);
	CHECK(list.back() == "RenoDX" && list.size() == 4 && changes.size() == 1);
	changes.clear();
	CHECK(disabled_addons(list, false, changes) == list && changes.empty());
	CHECK(disabled_addons({ "RenoDXExtra" }, false, changes).size() == 2); // only the exact add-on name counts
}

static void test_save_slots()
{
	namespace fs = std::filesystem;
	using namespace rdr2max;
	const fs::path base = fs::temp_directory_path() / "rdr2max-test-slots";
	std::error_code ec;
	fs::remove_all(base, ec);
	const fs::path profiles = base / "Profiles";
	const fs::path profile = profiles / "AF57090F";
	const fs::path state = base / "library";
	fs::create_directories(profile);
	fs::create_directories(profiles / "NOTAHEX!");
	fs::create_directories(state);

	CHECK(save_slots::slot_path(profile, 15).filename() == "SRDR30015");
	CHECK(save_slots::slot_path(profile, 3).filename() == "SRDR30003");
	CHECK(!save_slots::active_profile(profiles)); // no saves yet

	const std::string user0 = fake_save("Users own (5%)", "u0");
	const std::string user0_bak = fake_save("Users own (4%)", "u0b");
	const std::string autosave = fake_save("(Autosave) X (6%)", "auto");
	portable_file::write(save_slots::slot_path(profile, 0), user0);
	portable_file::write(save_slots::backup_path(save_slots::slot_path(profile, 0)), user0_bak);
	portable_file::write(save_slots::slot_path(profile, 15), autosave);
	CHECK(save_slots::active_profile(profiles) == std::optional<fs::path>(profile));
	CHECK(save_slots::newest_slot(profile).has_value());

	// New-save detection with RDR2's whole-second slot timestamps.
	{
		using namespace std::chrono_literals;
		const fs::file_time_type started = fs::file_time_type::clock::now();
		const save_slots::SlotStamp old_stamp { 15, started - 600s, 1000 };
		save_slots::SlotStamp truncated { 15, started - 800ms, 1004 }; // written in the start second
		CHECK(save_slots::is_new_save(old_stamp, truncated, started));
		CHECK(save_slots::is_new_save(std::nullopt, truncated, started));
		CHECK(!save_slots::is_new_save(truncated, truncated, started));   // unchanged file
		CHECK(!save_slots::is_new_save(std::nullopt, old_stamp, started)); // written long before
		const save_slots::SlotStamp later { 15, started + 3s, 1000 };
		CHECK(save_slots::is_new_save(old_stamp, later, started));
	}

	// Invalid input changes nothing.
	auto bad = save_slots::place(profile, state, "garbage", "t0");
	CHECK(!bad.ok() && !save_slots::read_journal(state));

	// First placement: highest empty manual slot, nothing backed up.
	const std::string lib1 = fake_save("Library one (7%)", "L1");
	auto placed = save_slots::place(profile, state, lib1, "t1");
	CHECK(placed.ok() && placed.slot == 14 && !placed.replaced_existing);
	CHECK(portable_file::read(save_slots::slot_path(profile, 14), 1 << 20) == std::optional<std::string>(lib1));
	auto journal = save_slots::read_journal(state);
	CHECK(journal && journal->slot == 14 && journal->previous == "empty" && save_slots::journal_slot_untouched(profile, *journal));

	// Second placement reuses our own slot and keeps "empty" as the original.
	const std::string lib2 = fake_save("Library two (8%)", "L2");
	placed = save_slots::place(profile, state, lib2, "t2");
	CHECK(placed.ok() && placed.slot == 14);
	journal = save_slots::read_journal(state);
	CHECK(journal && journal->previous == "empty");

	// Undo empties the slot again; the user's saves are untouched.
	CHECK(save_slots::undo(profile, state).empty());
	CHECK(!fs::exists(save_slots::slot_path(profile, 14)) && !save_slots::read_journal(state));
	CHECK(portable_file::read(save_slots::slot_path(profile, 0), 1 << 20) == std::optional<std::string>(user0));
	CHECK(!save_slots::undo(profile, state).empty()); // nothing left to undo

	// If the game saved over our slot, undo refuses and changes nothing.
	placed = save_slots::place(profile, state, lib1, "t3");
	const std::string game_wrote = fake_save("Game saved here (9%)", "G");
	portable_file::write(save_slots::slot_path(profile, placed.slot), game_wrote);
	CHECK(!save_slots::undo(profile, state).empty());
	CHECK(portable_file::read(save_slots::slot_path(profile, placed.slot), 1 << 20) == std::optional<std::string>(game_wrote));

	// All manual slots full: the oldest is backed up (with its .bak), replaced, and undo restores both.
	for (int slot = 1; slot <= 14; ++slot)
		portable_file::write(save_slots::slot_path(profile, slot), fake_save("Slot " + std::to_string(slot) + " (1%)", "s"));
	const auto old_time = fs::last_write_time(save_slots::slot_path(profile, 1)) - std::chrono::hours(24 * 365);
	fs::last_write_time(save_slots::slot_path(profile, 0), old_time); // slot 0 is now the oldest
	placed = save_slots::place(profile, state, lib2, "t4");
	CHECK(placed.ok() && placed.slot == 0 && placed.replaced_existing);
	CHECK(portable_file::read(placed.backup_folder / "SRDR30000", 1 << 20) == std::optional<std::string>(user0));
	CHECK(portable_file::read(placed.backup_folder / "SRDR30000.bak", 1 << 20) == std::optional<std::string>(user0_bak));
	CHECK(!fs::exists(save_slots::backup_path(save_slots::slot_path(profile, 0)))); // stale .bak moved aside
	CHECK(portable_file::read(save_slots::slot_path(profile, 0), 1 << 20) == std::optional<std::string>(lib2));
	CHECK(save_slots::undo(profile, state).empty());
	CHECK(portable_file::read(save_slots::slot_path(profile, 0), 1 << 20) == std::optional<std::string>(user0));
	CHECK(portable_file::read(save_slots::backup_path(save_slots::slot_path(profile, 0)), 1 << 20) == std::optional<std::string>(user0_bak));
	CHECK(portable_file::read(save_slots::slot_path(profile, 15), 1 << 20) == std::optional<std::string>(autosave)); // autosave never touched

	// A journal that names the autosave slot or garbage is ignored.
	portable_file::write(state / "slot-journal.ini", "slot=15\nwritten_checksum=00\nprevious=empty\n");
	CHECK(!save_slots::read_journal(state));
	fs::remove_all(base, ec);
}

static void test_live_quality_fields(const std::string &data_dir)
{
	using namespace rdr2max::quality;
	const std::string original = read_text(data_dir + "/system_v37.xml");
	auto xml = original;
	std::vector<std::string> errors;
	auto max = settings_xml::parse_profile(kDefaultProfileBody, errors);
	auto optimized = settings_xml::parse_profile(kOptimizedProfileBody, errors);
	CHECK(errors.empty() && optimized.size() + 1 == std::size(fields)); // plus reflection MSAA
	for (const auto &entry : optimized)
	{
		unsigned matches = 0;
		for (const auto &field : fields)
			if (entry.name == field.name) ++matches;
		CHECK(matches == 1);
	}
	Values before{}, after{}, restored{};
	std::string error;
	settings_xml::apply(xml, max);
	CHECK(from_xml(xml, before, error));
	settings_xml::apply(xml, optimized);
	CHECK(from_xml(xml, after, error) && before != after);
	settings_xml::apply(xml, max);
	CHECK(from_xml(xml, restored, error) && restored == before);
	settings_xml::apply(xml, {{"grassLod", "nan"}});
	CHECK(!from_xml(xml, restored, error) && error == "grassLod");
	settings_xml::apply(xml, {{"grassLod", "999"}});
	CHECK(!from_xml(xml, restored, error));
	CHECK(!from_xml("<graphics/>", restored, error));
}

static void test_focus_recovery()
{
    using namespace rdr2max::fullscreen;
    const Mode hdr { true, false, true };
    const Mode sdr { false, false, true };
    Recovery state;
    CHECK(state.sample(false, sdr, false, 0) == Action::None);
    CHECK(state.sample(true, hdr, false, 250) == Action::None);
    CHECK(state.sample(false, sdr, false, 500) == Action::None);
    CHECK(state.sample(true, sdr, false, 1000) == Action::None);
    CHECK(state.sample(true, sdr, true, 2100) == Action::None);
    CHECK(state.sample(true, sdr, false, 2350) == Action::Restore);
    CHECK(state.sample(true, sdr, false, 2600) == Action::None);
    CHECK(state.sample(true, hdr, false, 3000) == Action::Confirmed);
    CHECK(state.sample(false, sdr, false, 4000) == Action::None);
    CHECK(state.sample(true, hdr, false, 5000) == Action::None);
    CHECK(state.sample(true, hdr, false, 6000) == Action::None);
    CHECK(state.sample(false, sdr, false, 7000) == Action::None);
    CHECK(state.sample(true, sdr, false, 8000) == Action::None);
    CHECK(state.sample(true, sdr, false, 9000) == Action::Restore);
    CHECK(state.sample(true, sdr, false, 14100) == Action::Unconfirmed);
    CHECK(state.sample(true, sdr, false, 15000) == Action::None);
}

static void test_hunting_rules()
{
	using namespace rdr2max::hunting;
	Animal deer;
	deer.is_animal = true;
	deer.quality = 0;     // 1 star
	deer.cleanliness = 0; // shot with a shotgun
	deer.damaged = true;
	CHECK(is_game(deer));
	Fix fix = fix_for(deer);
	CHECK(fix.set_quality && fix.set_cleanliness && fix.clear_damaged && fix.any());

	Animal perfect = deer;
	perfect.quality = kQualityHigh;
	perfect.cleanliness = kCleanlinessPerfect;
	perfect.damaged = false;
	CHECK(!fix_for(perfect).any()); // already perfect: reads only

	Animal hit = perfect;
	hit.cleanliness = 1;
	fix = fix_for(hit);
	CHECK(!fix.set_quality && fix.set_cleanliness && !fix.clear_damaged);

	const auto left_alone = [&](void (*change)(Animal &)) {
		Animal a = deer;
		change(a);
		return !is_game(a) && !fix_for(a).any();
	};
	CHECK(left_alone([](Animal &a) { a.is_animal = false; }));
	CHECK(left_alone([](Animal &a) { a.is_human = true; }));
	CHECK(left_alone([](Animal &a) { a.is_player = true; }));
	CHECK(left_alone([](Animal &a) { a.has_owner = true; }));
	CHECK(left_alone([](Animal &a) { a.is_player_mount = true; }));
	CHECK(left_alone([](Animal &a) { a.rarity = kRarityLegendary; }));
	CHECK(left_alone([](Animal &a) { a.skinned = true; }));
	CHECK(left_alone([](Animal &a) { a.quality = kQualityInvalid; }));
	Animal rare = deer;
	rare.rarity = 1; // ARL_RARE is still ordinary game
	CHECK(is_game(rare));
}

int main(int argc, char **argv)
{
	const std::string data_dir = argc > 1 ? argv[1] : "tests/data";
	const std::string dll = argc > 2 ? argv[2] : "";
	const std::string rva = argc > 3 ? argv[3] : "";

	test_pattern();
	test_settings_xml(data_dir);
	test_ngx_params();
	test_focus_recovery();
	test_live_quality_fields(data_dir);
	test_pe_exports(dll, rva);
	test_status_report();
	test_rtss_cfg();
	test_save_library();
	test_save_slots();
	test_thumbnail();
	test_hdr_mode();
	test_ccd_pick();
	test_hunting_rules();
	test_cloth_patch();
	test_intro_skip();

	std::printf("%d checks, %d failed\n", g_checks, g_failures);
	return g_failures == 0 ? 0 : 1;
}
