// windows.h first: ReShade's headers use __uuidof, which MinGW declares there.
#include <windows.h>
#include <shellapi.h>
#define ImTextureID ImU64
#include <imgui.h>
#include <reshade_overlay.hpp>

#include "quick_save_ui.hpp"
#include "options.hpp"
#include "quick_save.hpp"
#include "reshade_abi.hpp"
#include "status.hpp"
#include "ui_style.hpp"
#include "win_util.hpp"

#include <algorithm>
#include <bitset>
#include <ctime>
#include <map>
#include <set>
#include <string>

namespace fs = std::filesystem;
namespace api = reshade::api;

namespace rdr2max::quick_save_ui
{
	namespace
	{
		using save_library::Entry;
		using save_library::Kind;

		constexpr float kThumbHeightEm = 5.0f; // thumbnail height in font heights
		constexpr int kDefaultKey = VK_F5;

		// ------------------------------------------------------------ thumbnails (GPU)

		struct Texture
		{
			api::resource resource { 0 };
			api::resource_view view { 0 };
			uint32_t width = 0, height = 0;
			bool requested = false;
			bool missing = false; // no thumbnail stored, or upload failed
		};

		api::device *g_device = nullptr;
		std::map<fs::path, Texture> g_textures;
		std::shared_ptr<const quick_save::LibraryEntries> g_checked_entries;

		void destroy(Texture &texture)
		{
			if (g_device == nullptr)
				return;
			if (texture.view.handle != 0)
				reshade_abi::device_destroy_resource_view(g_device, texture.view);
			if (texture.resource.handle != 0)
				reshade_abi::device_destroy_resource(g_device, texture.resource);
			texture.view = { 0 };
			texture.resource = { 0 };
		}

		bool upload(Texture &texture, const save_library::Thumbnail &thumbnail)
		{
			if (g_device == nullptr || !thumbnail.valid())
				return false;
			const api::resource_desc desc(thumbnail.width, thumbnail.height, 1, 1, api::format::r8g8b8a8_unorm, 1,
				api::memory_heap::default_, api::resource_usage::shader_resource);
			api::subresource_data data;
			data.data = const_cast<uint8_t *>(thumbnail.rgba.data());
			data.row_pitch = thumbnail.width * 4;
			data.slice_pitch = thumbnail.width * thumbnail.height * 4;
			if (!reshade_abi::device_create_resource(g_device, desc, &data, api::resource_usage::shader_resource, texture.resource))
				return false;
			if (!reshade_abi::device_create_resource_view(g_device, texture.resource, api::resource_usage::shader_resource,
					api::resource_view_desc(api::format::r8g8b8a8_unorm), texture.view))
			{
				reshade_abi::device_destroy_resource(g_device, texture.resource);
				texture.resource = { 0 };
				return false;
			}
			texture.width = thumbnail.width;
			texture.height = thumbnail.height;
			return true;
		}

		// Uploads thumbnails the worker has read, and drops textures of
		// entries that are gone.
		void update_textures(api::effect_runtime *runtime, const quick_save::View &view)
		{
			api::device *const device = reshade_abi::runtime_device(runtime);
			if (device != g_device)
			{
				// release_textures() runs before a device goes away; if that was
				// missed, the old handles belong to a dead device: forget them.
				if (!g_textures.empty())
					log(LogLevel::Warning, "Quick Saves: thumbnail textures were not released before the device changed");
				g_textures.clear();
				g_device = device;
			}
			for (auto &[folder, thumbnail] : quick_save::take_loaded_thumbnails())
			{
				const auto it = g_textures.find(folder);
				if (it == g_textures.end())
					continue;
				it->second.missing = !upload(it->second, thumbnail);
			}
			if (g_checked_entries == view.entries)
				return;
			g_checked_entries = view.entries;
			std::set<fs::path> live;
			for (const Entry &entry : view.entries->quick)
				live.insert(entry.folder);
			for (const Entry &entry : view.entries->autos)
				live.insert(entry.folder);
			for (auto it = g_textures.begin(); it != g_textures.end();)
			{
				if (live.count(it->first) == 0)
				{
					destroy(it->second);
					it = g_textures.erase(it);
				}
				else
					++it;
			}
		}

		// ------------------------------------------------------------ keys

		int g_assigning = -1; // key slot waiting for a key press, or -1
		std::bitset<256> g_held_when_assigning;

		std::string key_name(int vk)
		{
			if (vk <= 0 || vk > 255)
				return "Not set";
			UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
			switch (vk)
			{
			case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
			case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_DIVIDE: case VK_RCONTROL: case VK_RMENU:
				scan |= 0x100; // extended key
				break;
			default:
				break;
			}
			wchar_t name[64] = {};
			if (scan != 0 && GetKeyNameTextW(static_cast<LONG>(scan << 16), name, 64) > 0)
				return win::to_utf8(name);
			char fallback[16];
			std::snprintf(fallback, sizeof(fallback), "Key 0x%02X", vk);
			return fallback;
		}

		bool is_down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

		void poll_assignment(void (*save_config)())
		{
			if (g_assigning < 0)
				return;
			if (is_down(VK_ESCAPE))
			{
				g_assigning = -1;
				return;
			}
			for (int vk = 0x08; vk < 256; ++vk)
			{
				const bool down = is_down(vk);
				if (!down)
				{
					g_held_when_assigning.reset(vk); // released: may be assigned when pressed again
					continue;
				}
				if (g_held_when_assigning.test(vk))
					continue;
				// Generic modifier codes stand for their left/right versions.
				if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU)
					continue;
				for (int other = 0; other < quick_save::kMaxKeys; ++other)
					if (other != g_assigning && options().quick_save_keys[other].load() == vk)
						options().quick_save_keys[other] = 0; // one key, one slot
				options().quick_save_keys[g_assigning] = vk;
				save_config();
				g_assigning = -1;
				return;
			}
		}

		void start_assignment(int slot)
		{
			g_assigning = slot;
			g_held_when_assigning.reset();
			for (int vk = 0x08; vk < 256; ++vk)
				if (is_down(vk))
					g_held_when_assigning.set(vk); // e.g. the mouse/Enter that pressed the button
		}

		// ------------------------------------------------------------ helpers

		std::string local_time(int64_t unix_seconds)
		{
			const std::time_t t = static_cast<std::time_t>(unix_seconds);
			std::tm local {};
			if (localtime_s(&local, &t) != 0)
				return "?";
			char text[32];
			std::strftime(text, sizeof(text), "%d %b %Y  %H:%M", &local);
			return text;
		}

		void colored_wrapped(const ImVec4 &color, const std::string &text)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, color);
			ImGui::TextWrapped("%s", text.c_str());
			ImGui::PopStyleColor();
		}

		// Confirmation dialog state (one at a time).
		enum class Confirm { None, Load, Remove, Keep, Undo };
		Confirm g_confirm = Confirm::None;
		Entry g_confirm_entry;
		Kind g_keep_kind = Kind::Quick;
		int g_keep_value = 0;
		size_t g_keep_removes = 0;
		constexpr const char *kConfirmPopup = "Quick Saves##confirm";

		void ask(Confirm what)
		{
			g_confirm = what;
			ImGui::OpenPopup(kConfirmPopup, 0);
		}

		// ------------------------------------------------------------ sections

		void draw_header(const quick_save::View &view)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, ui::kAccent);
			ImGui::TextUnformatted("QUICK SAVES");
			ImGui::PopStyleColor();
			ImGui::SameLine();
			ImGui::TextDisabled("story mode  |  saves are copied to your library, never deleted from the game");

			if (!view.hook_ready)
			{
				colored_wrapped(ui::kOrange, "Saving is off: " + view.hook_text + ". Install Script Hook RDR2 (ScriptHookRDR2.dll and dinput8.dll "
					"from dev-c.com) into the game folder. Loading from the library below works without it.");
			}
			else if (view.phase == quick_save::Phase::Saving || view.phase == quick_save::Phase::Capturing)
				colored_wrapped(ui::kAmber, "Saving...");
			else if (view.phase == quick_save::Phase::Copying)
				colored_wrapped(ui::kAmber, "The game is writing the save; it goes into the library as soon as the file appears (the game sometimes takes a minute or more)");
			else if (!view.blocked_reason.empty())
				colored_wrapped(ui::kGrey, "Saving paused: " + view.blocked_reason);
			else
				colored_wrapped(ui::kGreen, "Ready to save");

			if (!view.last_message.empty())
			{
				const int64_t age = std::max<int64_t>(0, static_cast<int64_t>(std::time(nullptr)) - view.last_message_unix);
				std::string when = age < 60 ? "just now" : age < 3600 ? std::to_string(age / 60) + " min ago" : local_time(view.last_message_unix);
				colored_wrapped(view.last_ok ? ui::kGreen : ui::kRed, view.last_message + "  (" + when + ")");
			}
		}

		void draw_keys(void (*save_config)())
		{
			ImGui::SeparatorText("Quick Save keys");
			for (int slot = 0; slot < quick_save::kMaxKeys; ++slot)
			{
				ImGui::PushID(slot);
				const int vk = options().quick_save_keys[slot].load();
				const std::string label = g_assigning == slot ? "Press a key... (Esc cancels)" : key_name(vk);
				if (ImGui::Button((label + "##key").c_str(), ImVec2(ImGui::GetFontSize() * 11.0f, 0)))
					start_assignment(slot);
				ImGui::SetItemTooltip("Click, then press the key to use for Quick Save.");
				ImGui::SameLine();
				ImGui::BeginDisabled(vk == 0);
				if (ImGui::SmallButton("Clear"))
				{
					options().quick_save_keys[slot] = 0;
					save_config();
				}
				ImGui::EndDisabled();
				if (slot + 1 < quick_save::kMaxKeys)
					ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
				ImGui::PopID();
			}
			if (ImGui::SmallButton("Reset to F5"))
			{
				options().quick_save_keys[0] = kDefaultKey;
				for (int slot = 1; slot < quick_save::kMaxKeys; ++slot)
					options().quick_save_keys[slot] = 0;
				save_config();
			}
			ImGui::SameLine();
			ImGui::TextDisabled("Each key saves on its own. Keys do nothing while this overlay is open.");
		}

		void draw_auto(const quick_save::View &view, void (*save_config)())
		{
			ImGui::SeparatorText("Auto Save");
			bool enabled = options().auto_save.load();
			if (ImGui::Checkbox("Auto Save every", &enabled))
			{
				options().auto_save = enabled;
				save_config();
				quick_save::request_auto_timer_restart();
			}
			ImGui::SameLine();
			int minutes = std::clamp(options().auto_save_minutes.load(), quick_save::kMinAutoMinutes, quick_save::kMaxAutoMinutes);
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
			if (ImGui::SliderInt("##minutes", &minutes, quick_save::kMinAutoMinutes, quick_save::kMaxAutoMinutes,
					minutes == 1 ? "%d minute" : "%d minutes", ImGuiSliderFlags_AlwaysClamp))
			{
				options().auto_save_minutes = minutes;
				save_config();
				quick_save::request_auto_timer_restart();
			}
			if (enabled)
			{
				ImGui::SameLine();
				if (view.seconds_to_auto_save > 0)
					ImGui::TextDisabled("Next save in %lld:%02lld", static_cast<long long>(view.seconds_to_auto_save / 60),
						static_cast<long long>(view.seconds_to_auto_save % 60));
				else if (view.seconds_to_auto_save == 0 && !view.blocked_reason.empty())
					ImGui::TextDisabled("Due: waiting until the game allows saving (%s)", view.blocked_reason.c_str());
				else if (view.seconds_to_auto_save == 0)
					ImGui::TextDisabled("Due: saving now");
				else
					ImGui::TextDisabled("Needs Script Hook RDR2");
			}
			ImGui::TextDisabled("A Quick Save restarts the countdown.");
		}

		void draw_undo(const quick_save::View &view)
		{
			if (!view.journal)
				return;
			ImGui::Spacing();
			const std::string slot_name = "slot file SRDR300" + std::string(view.journal->slot < 10 ? "0" : "") + std::to_string(view.journal->slot);
			if (view.journal->slot_untouched)
			{
				colored_wrapped(ui::kGrey, "Last load: \"" + view.journal->title + "\" is in " + slot_name + ".");
				ImGui::SameLine();
				if (ImGui::SmallButton("Undo load"))
					ask(Confirm::Undo);
				ImGui::SetItemTooltip("Put back what that game slot held before (from the backup in the library folder).");
			}
			else
				colored_wrapped(ui::kGrey, "Last load: the game has saved into " + slot_name + " since, so Undo is no longer offered. "
					"The save that was there before is still in the library folder under slot-backups.");
		}

		void draw_entry(const Entry &entry, bool busy)
		{
			ImGui::PushID(entry.folder.u8string().c_str());
			const float thumb_h = ImGui::GetFontSize() * kThumbHeightEm;
			const float thumb_w = thumb_h * 16.0f / 9.0f;
			const float row_h = thumb_h + ImGui::GetStyle().ItemSpacing.y;

			if (!ImGui::IsRectVisible(ImVec2(thumb_w * 4.0f, row_h)))
			{
				ImGui::Dummy(ImVec2(thumb_w, thumb_h)); // off screen: keep the layout, skip the work
				ImGui::PopID();
				return;
			}

			Texture &texture = g_textures[entry.folder];
			if (!texture.requested && entry.has_thumbnail)
			{
				texture.requested = true;
				quick_save::request_thumbnail(entry.folder);
			}
			if (texture.view.handle != 0)
			{
				// Fit the stored thumbnail into the 16:9 box.
				const float scale = std::min(thumb_w / texture.width, thumb_h / texture.height);
				ImGui::Image(texture.view.handle, ImVec2(texture.width * scale, texture.height * scale), ImVec2(0, 0), ImVec2(1, 1));
			}
			else
			{
				ImGui::BeginChild("##nothumb", ImVec2(thumb_w, thumb_h), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
				ImGui::TextDisabled(entry.has_thumbnail && !texture.missing ? "loading..." : "no picture");
				ImGui::EndChild();
			}

			ImGui::SameLine();
			ImGui::BeginGroup();
			if (!entry.readable)
			{
				colored_wrapped(ui::kRed, "Damaged copy (" + entry.folder.filename().u8string() + ")");
				ImGui::TextDisabled("%s", local_time(entry.created_unix).c_str());
			}
			else
			{
				ImGui::TextUnformatted(entry.title.c_str());
				ImGui::TextDisabled("%s", local_time(entry.created_unix).c_str());
			}
			ImGui::BeginDisabled(busy || !entry.readable);
			if (ImGui::Button("Load", ImVec2(ImGui::GetFontSize() * 6.0f, 0)))
			{
				g_confirm_entry = entry;
				ask(Confirm::Load);
			}
			ImGui::EndDisabled();
			ImGui::SetItemTooltip("Make this your most recent save in the game (the slot it goes into is backed up first, and Undo puts it back).");
			ImGui::SameLine();
			ImGui::BeginDisabled(busy);
			if (ImGui::Button("Delete", ImVec2(ImGui::GetFontSize() * 6.0f, 0)))
			{
				g_confirm_entry = entry;
				ask(Confirm::Remove);
			}
			ImGui::EndDisabled();
			ImGui::SetItemTooltip("Delete this copy from the library. The game's own saves are not touched.");
			ImGui::EndGroup();
			ImGui::PopID();
		}

		void draw_list(Kind kind, const std::vector<Entry> &entries, bool busy, void (*save_config)())
		{
			std::atomic<int> &keep_option = kind == Kind::Quick ? options().keep_quick : options().keep_auto;
			int keep = std::clamp(keep_option.load(), static_cast<int>(save_library::kMinKeep), static_cast<int>(save_library::kMaxKeep));
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
			const int before = keep;
			if (ImGui::SliderInt("Keep last", &keep, static_cast<int>(save_library::kMinKeep), static_cast<int>(save_library::kMaxKeep), "%d",
					ImGuiSliderFlags_AlwaysClamp) &&
				keep != before)
			{
				if (static_cast<size_t>(keep) < entries.size())
				{
					// Lowering below what's stored removes the oldest: ask first.
					g_keep_kind = kind;
					g_keep_value = keep;
					g_keep_removes = entries.size() - static_cast<size_t>(keep);
					ask(Confirm::Keep);
				}
				else
				{
					keep_option = keep;
					save_config();
				}
			}
			ImGui::SameLine();
			ImGui::TextDisabled("%zu stored", entries.size());

			if (entries.empty())
			{
				ImGui::TextDisabled(kind == Kind::Quick ? "No Quick Saves yet. Press a Quick Save key in the game." : "No Auto Saves yet.");
				return;
			}
			ImGui::BeginChild(kind == Kind::Quick ? "##quicklist" : "##autolist", ImVec2(0.0f, ImGui::GetFontSize() * 30.0f), ImGuiChildFlags_Borders, 0);
			for (const Entry &entry : entries)
				draw_entry(entry, busy);
			ImGui::EndChild();
		}

		void draw_confirm(void (*save_config)())
		{
			if (!ImGui::BeginPopupModal(kConfirmPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
				return;
			bool confirmed = false;
			const char *button = "OK";
			switch (g_confirm)
			{
			case Confirm::Load:
				ImGui::Text("Load \"%s\"?", g_confirm_entry.title.c_str());
				ImGui::TextWrapped("It becomes your most recent save in the game. An empty manual slot is used when there is one; otherwise the "
					"oldest manual slot, which is backed up first. Your autosave is never touched, and Undo puts the slot back.");
				ImGui::TextWrapped("The game itself has to load it: Story mode continues from your most recent save.");
				button = "Load";
				break;
			case Confirm::Remove:
				ImGui::Text("Delete \"%s\" from the library?", g_confirm_entry.title.c_str());
				ImGui::TextDisabled("Saved %s. The game's own saves are not touched.", local_time(g_confirm_entry.created_unix).c_str());
				button = "Delete";
				break;
			case Confirm::Keep:
				ImGui::Text("Keep only the last %d %s?", g_keep_value, g_keep_kind == Kind::Quick ? "Quick Saves" : "Auto Saves");
				ImGui::Text("This deletes the %zu oldest from the library.", g_keep_removes);
				button = "Delete oldest";
				break;
			case Confirm::Undo:
				ImGui::TextWrapped("Put back what the game slot held before the last load?");
				button = "Undo";
				break;
			case Confirm::None:
				ImGui::CloseCurrentPopup();
				ImGui::EndPopup();
				return;
			}
			ImGui::Spacing();
			if (ImGui::Button(button, ImVec2(ImGui::GetFontSize() * 8.0f, 0)))
				confirmed = true;
			ImGui::SameLine();
			const bool cancelled = ImGui::Button("Cancel", ImVec2(ImGui::GetFontSize() * 8.0f, 0));
			if (confirmed)
			{
				switch (g_confirm)
				{
				case Confirm::Load: quick_save::request_load(g_confirm_entry); break;
				case Confirm::Remove: quick_save::request_remove(g_confirm_entry); break;
				case Confirm::Undo: quick_save::request_undo_load(); break;
				case Confirm::Keep:
					(g_keep_kind == Kind::Quick ? options().keep_quick : options().keep_auto) = g_keep_value;
					save_config();
					quick_save::request_enforce_keep();
					break;
				case Confirm::None: break;
				}
			}
			if (confirmed || cancelled)
			{
				g_confirm = Confirm::None;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}

		void draw_footer(const quick_save::View &view)
		{
			ImGui::Spacing();
			ImGui::TextDisabled("Library: %s", view.library_path.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Open folder") && !view.library_path.empty())
				ShellExecuteW(nullptr, L"open", win::from_utf8(view.library_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
			if (!view.profile_found)
				colored_wrapped(ui::kOrange, "RDR2's save folder (Documents\\Rockstar Games\\Red Dead Redemption 2\\Profiles) was not found, so Load is not possible.");
		}
	}

	void draw(api::effect_runtime *runtime, void (*save_config)())
	{
		const quick_save::View view = quick_save::view();
		update_textures(runtime, view);
		poll_assignment(save_config);

		const bool busy = view.phase != quick_save::Phase::Idle;
		draw_header(view);
		draw_keys(save_config);
		draw_auto(view, save_config);
		draw_undo(view);
		ImGui::Spacing();
		if (ImGui::BeginTabBar("##lists", 0))
		{
			const std::string quick_label = "Quick Saves (" + std::to_string(view.entries->quick.size()) + ")###quick";
			if (ImGui::BeginTabItem(quick_label.c_str(), nullptr, 0))
			{
				draw_list(Kind::Quick, view.entries->quick, busy, save_config);
				ImGui::EndTabItem();
			}
			const std::string auto_label = "Auto Saves (" + std::to_string(view.entries->autos.size()) + ")###auto";
			if (ImGui::BeginTabItem(auto_label.c_str(), nullptr, 0))
			{
				draw_list(Kind::Auto, view.entries->autos, busy, save_config);
				ImGui::EndTabItem();
			}
			ImGui::EndTabBar();
		}
		draw_footer(view);
		draw_confirm(save_config);
	}

	void release_textures()
	{
		for (auto &[folder, texture] : g_textures)
			destroy(texture);
		g_textures.clear();
		g_device = nullptr;
		g_checked_entries.reset();
	}

	bool assigning_key()
	{
		return g_assigning >= 0;
	}

	// ---------------------------------------------------------------- save toast

	void draw_toast(api::effect_runtime *)
	{
		if (!quick_save::notice_showing())
			return;
		const quick_save::Notice notice = quick_save::notice();
		if (notice.id == 0)
			return;
		using NoticeKind = quick_save::Notice::Kind;
		const ULONGLONG shown_for = GetTickCount64() - notice.since;
		const ULONGLONG lifetime = quick_save::notice_lifetime(notice.kind);
		if (shown_for >= lifetime)
			return;
		const ULONGLONG fade = quick_save::kNoticeFadeMs;
		const float alpha = shown_for + fade > lifetime ? static_cast<float>(lifetime - shown_for) / static_cast<float>(fade) : 1.0f;

		const ImVec4 &colour = notice.kind == NoticeKind::Saved ? ui::kGreen : notice.kind == NoticeKind::NotSaved ? ui::kRed : ui::kAmber;
		const float em = ImGui::GetFontSize();
		const ImGuiIO &io = ImGui::GetIO();
		ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.06f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
		ImGui::SetNextWindowBgAlpha(0.82f);
		ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.4f * em);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(1.1f * em, 0.7f * em));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
		ImGui::PushStyleColor(ImGuiCol_Border, colour);
		constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
			ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_AlwaysAutoResize |
			ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;
		if (ImGui::Begin("##RDR2MaxSaveToast", nullptr, kFlags))
		{
			ImGui::TextColored(colour, "%s", notice.headline.c_str());
			if (!notice.detail.empty())
				ImGui::TextColored(ui::kGrey, "%s", notice.detail.c_str());
		}
		ImGui::End();
		ImGui::PopStyleColor(1);
		ImGui::PopStyleVar(4);
	}
}
