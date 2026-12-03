// Per-feature status shown in the overlay, plus logging.
//
// Every feature reports what it is doing here instead of failing silently, so
// a game update that breaks one part shows up as a readable message (and a
// ReShade.log line) while the other parts keep working.
//
// The same information is also kept for a status report file
// (RDR2Max-status.txt, written by addon_main.cpp) so the results of a run can
// be read afterwards without opening the game or the overlay.
#pragma once

#include <cstdint>
#include <string>

namespace rdr2max
{
	enum class Feature { BlackBars, Settings, Api, Dlss, Dlaa, DlssPreset, RockstarOverlay, NvidiaProfile, RtssLimit, FileGuard, QuickSaves, Hdr, CpuLock, Cloth, Hunting, IntroSkip, LiveQuality, Count };
	enum class State { Off, Working, Ok, Warning, Error };

	struct StatusEntry
	{
		State state = State::Off;
		std::string message;
	};

	// Updates the entry and logs the message when it changed.
	void set_status(Feature feature, State state, const std::string &message);
	StatusEntry get_status(Feature feature);

	enum class LogLevel { Error = 1, Warning = 2, Info = 3 };
	using LogSink = void (*)(LogLevel level, const char *message);

	// Messages always go to the session log kept for the report; they reach
	// ReShade.log only while a sink is installed (ReShade registered).
	void set_log_sink(LogSink sink);
	void log(LogLevel level, const std::string &message);

	const char *feature_name(Feature feature);
	const char *state_name(State state); // "Active", "Working", "Attention", "Failed", "Off"

	// Increases on every status change or log message. The report writer
	// compares it to decide whether the file needs rewriting.
	uint64_t status_revision();

	// Plain-text report: the given header lines, one line per feature
	// ("<feature>: <state> - <message>"), then the session log, oldest first.
	// The log keeps the most recent kMaxReportLogLines messages.
	inline constexpr size_t kMaxReportLogLines = 400;
	std::string build_report(const std::string &header);
}
