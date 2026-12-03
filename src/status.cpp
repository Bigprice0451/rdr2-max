#include "status.hpp"
#include <atomic>
#include <chrono>
#include <ctime>
#include <deque>
#include <mutex>

namespace rdr2max
{
	namespace
	{
		std::mutex g_mutex;
		StatusEntry g_entries[static_cast<size_t>(Feature::Count)];
		std::atomic<LogSink> g_sink { nullptr };
		std::atomic<uint64_t> g_revision { 0 };

		std::mutex g_log_mutex;
		std::deque<std::string> g_session_log; // "HH:MM:SS LEVEL message"

		const char *level_name(LogLevel level)
		{
			switch (level)
			{
			case LogLevel::Error: return "ERROR";
			case LogLevel::Warning: return "WARN ";
			default: return "INFO ";
			}
		}

		std::string local_clock()
		{
			const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
			std::tm parts {};
#ifdef _WIN32
			localtime_s(&parts, &now);
#else
			localtime_r(&now, &parts);
#endif
			char text[16];
			std::strftime(text, sizeof(text), "%H:%M:%S", &parts);
			return text;
		}
	}

	const char *feature_name(Feature feature)
	{
		switch (feature)
		{
		case Feature::BlackBars: return "Black bars";
		case Feature::LiveQuality: return "Live graphics preset";
		case Feature::Settings: return "Max settings";
		case Feature::Api: return "Graphics API";
		case Feature::Dlss: return "DLSS DLL";
		case Feature::Dlaa: return "DLAA / DLSS Quality";
		case Feature::DlssPreset: return "DLSS preset";
		case Feature::RockstarOverlay: return "Rockstar overlay";
		case Feature::NvidiaProfile: return "NVIDIA profile";
		case Feature::RtssLimit: return "RTSS FPS cap";
		case Feature::FileGuard: return "Purge protection";
		case Feature::QuickSaves: return "Quick Saves";
		case Feature::Hdr: return "HDR (Psycho V)";
		case Feature::CpuLock: return "X3D CCD lock";
		case Feature::Cloth: return "Cloth physics 60 Hz";
		case Feature::Hunting: return "Perfect hunting";
		case Feature::IntroSkip: return "Skip intro videos";
		default: return "?";
		}
	}

	const char *state_name(State state)
	{
		switch (state)
		{
		case State::Ok: return "Active";
		case State::Working: return "Working";
		case State::Warning: return "Attention";
		case State::Error: return "Failed";
		default: return "Off";
		}
	}

	void set_status(Feature feature, State state, const std::string &message)
	{
		{
			const std::lock_guard<std::mutex> lock(g_mutex);
			StatusEntry &entry = g_entries[static_cast<size_t>(feature)];
			if (entry.state == state && entry.message == message)
				return;
			entry.state = state;
			entry.message = message;
		}
		++g_revision;

		const LogLevel level = state == State::Error ? LogLevel::Error : state == State::Warning ? LogLevel::Warning : LogLevel::Info;
		log(level, std::string(feature_name(feature)) + ": " + message);
	}

	StatusEntry get_status(Feature feature)
	{
		const std::lock_guard<std::mutex> lock(g_mutex);
		return g_entries[static_cast<size_t>(feature)];
	}

	void set_log_sink(LogSink sink) { g_sink.store(sink); }

	void log(LogLevel level, const std::string &message)
	{
		{
			const std::lock_guard<std::mutex> lock(g_log_mutex);
			g_session_log.push_back(local_clock() + " " + level_name(level) + " " + message);
			while (g_session_log.size() > kMaxReportLogLines)
				g_session_log.pop_front();
		}
		++g_revision;

		// ReShade puts the add-on's name in front of every line itself, so the
		// lines show up in ReShade.log as "[RDR2 Max] <message>".
		if (const LogSink sink = g_sink.load())
			sink(level, message.c_str());
	}

	uint64_t status_revision() { return g_revision.load(); }

	std::string build_report(const std::string &header)
	{
		std::string report = header;
		if (!report.empty() && report.back() != '\n')
			report += '\n';

		report += "\n== Features\n";
		for (size_t i = 0; i < static_cast<size_t>(Feature::Count); ++i)
		{
			const Feature feature = static_cast<Feature>(i);
			const StatusEntry entry = get_status(feature);
			report += std::string(feature_name(feature)) + ": " + state_name(entry.state);
			if (!entry.message.empty())
				report += " - " + entry.message;
			report += '\n';
		}

		report += "\n== Log (this session, oldest first)\n";
		const std::lock_guard<std::mutex> lock(g_log_mutex);
		for (const std::string &line : g_session_log)
			report += line + '\n';
		return report;
	}
}
